#include "assistant_fixtures.h"
#include "ai/Applier.h"
#include "ai/ChartSnapshot.h"
#include "ai/ClaudeBackends.h"
#include "ai/Describer.h"
#include "ai/PromptBuilder.h"
#include "ai/JsonExtractor.h"
#include "doc/Document.h"
#include "model/ColorRules.h"
#include "model/FileFormat.h"
#include "model/GitLab.h"
#include "model/ObjectStyle.h"
#include "model/PlanSummary.h"
#include "model/Operations.h"
#include "model/Baseline.h"
#include "model/CriticalPath.h"
#include "model/Deadlines.h"
#include "model/Interchange.h"
#include "model/ResourceLeveling.h"
#include "model/ResourceUtilization.h"
#include "model/Scheduler.h"
#include "render/Grouping.h"
#include "model/ChartCommand.h"
#include "model/Filter.h"
#include "model/Folding.h"
#include "render/Anchors.h"
#include "render/ChartMetrics.h"
#include "render/DeadlineMark.h"
#include "render/DesignReview.h"
#include "render/Geometry.h"
#include "render/ChartPicture.h"
#include "render/ChartRenderer.h"
#include "render/ClipboardExport.h"
#include "render/LabelColumn.h"
#include "render/LabelPlacement.h"
#include "render/PptxChartRenderer.h"
#include "render/PptxDrawing.h"
#include "render/SmartGuides.h"
#include "render/SwimlaneLayout.h"
#include "model/TimeScale.h"
#include "model/TemplateLibrary.h"
#include "model/ThemeLibrary.h"

#include <QDir>
#include <QDomDocument>
#include <QFile>
#include <QGuiApplication>
#include <QJsonArray>
#include <QJsonDocument>
#include <QLocale>
#include <QProcess>
#include <QStandardPaths>
#include <QTimeZone>
#include <QTemporaryDir>
#include <QTest>

namespace {

const QDate kMonday(2026, 9, 21);

const QDate kGitLabToday(2027, 1, 1);

// The template tests' plan: two weeks' work from kMonday, on a four-week page, with a run
// behind it (the Mac's TemplateTests.plan).
ChartProject templatePlan()
{
    ChartModel m = ChartModel::makeNew(kMonday);
    m.projectEnd = QDate(2026, 10, 19);
    const QUuid ana = m.addResource(QStringLiteral("Ana"));
    m.findResource(ana)->setLeave({{QDate(2026, 10, 1), QDate(2026, 10, 2), {}}});
    ExternalRef user;
    user.connection = QUuid::createUuid();
    user.kind = QStringLiteral("user");
    user.id = QStringLiteral("7");
    m.findResource(ana)->external = user;
    GanttItem phase = GanttItem::make(ItemKind::Summary, kMonday, 0);
    phase.name = QStringLiteral("Phase");
    phase.duration = 5;
    phase.isCollapsed = true;
    GanttItem build = GanttItem::make(ItemKind::Task, kMonday, 1);
    build.name = QStringLiteral("Build");
    build.duration = 5;
    build.parent = phase.id;
    build.resourceIDs = {ana};
    build.percentComplete = 0.6;
    build.notes = QStringLiteral("Two parts");
    build.isLocked = true;
    build.deadline = QDate(2026, 9, 25);
    ExternalRef issue = user;
    issue.kind = QStringLiteral("issue");
    issue.id = QStringLiteral("42");
    build.external = issue;
    GanttItem done = GanttItem::make(ItemKind::Milestone, kMonday.addDays(7), 2);
    done.name = QStringLiteral("Done");
    done.duration = 0;
    m.items = {phase, build, done};
    m.dependencies = {Dependency{QUuid::createUuid(), build.id, done.id}};
    Scheduler::normalize(m);
    Baseline::set(m);
    m.showsBaseline = true;
    ChartProject p = ChartProject::make(m);
    Connection c;
    c.id = QUuid::createUuid();
    c.kind = QStringLiteral("gitlab");
    p.connections = {c};
    return p;
}

const GanttItem &itemNamed(const ChartModel &m, const QString &name)
{
    return *std::find_if(m.items.cbegin(), m.items.cend(), [&](const GanttItem &it) { return it.name == name; });
}

bool hasNoRecord(const ChartProject &p)
{
    const ChartModel &m = p.activeChart();
    return p.connections.isEmpty() && !m.hasBaseline() && !m.baselineSetAt && !m.showsBaseline
        && std::all_of(m.items.cbegin(), m.items.cend(), [](const GanttItem &it) { return it.percentComplete == 0 && !it.external; })
        && std::all_of(m.resources.cbegin(), m.resources.cend(), [](const Resource &r) { return r.leave.isEmpty() && !r.external; });
}

QStringList templateNames(const QVector<ChartTemplate> &templates)
{
    QStringList out;
    for (const ChartTemplate &t : templates)
        out << t.name;
    return out;
}

// The machine's time zone, as this process sees it, until it goes out of scope. Windows' C
// runtime doesn't know zones by name, so there it's the zone's standard offset all year, and
// the clock changes themselves are only tested elsewhere.
class InTimeZone
{
public:
    explicit InTimeZone(const QByteArray &zone) : m_before(qgetenv("TZ")), m_had(qEnvironmentVariableIsSet("TZ"))
    {
#ifdef Q_OS_WIN
        // Its sign is POSIX's: how far behind UTC.
        const QTimeZone named(zone);
        if (!named.isValid())
            qFatal("no time zone %s", zone.constData());
        const int behind = -named.standardTimeOffset(QDateTime::currentDateTimeUtc()) / 60;
        qputenv("TZ", QStringLiteral("XXX%1%2:%3").arg(behind < 0 ? "-" : "").arg(std::abs(behind) / 60).arg(std::abs(behind) % 60, 2, 10, QLatin1Char('0')).toLatin1());
#else
        qputenv("TZ", zone);
#endif
        tzset();
    }
    ~InTimeZone()
    {
        if (m_had)
            qputenv("TZ", m_before);
        else
            qunsetenv("TZ");
        tzset();
    }

private:
    QByteArray m_before;
    bool m_had;
};

constexpr const char *kSavedDayZones[] = {"UTC", "Europe/London", "America/New_York", "America/Los_Angeles", "Pacific/Honolulu",
                                          "America/Santiago", "Asia/Kolkata", "Asia/Tokyo", "Australia/Brisbane", "Australia/Lord_Howe",
                                          "Australia/Sydney", "Pacific/Auckland", "Pacific/Chatham"};

// A file holding every kind of day that's saved as a moment, each written by `saved`: the
// title's date is others[0], the baseline others[1] to [2], an earlier one [0] to [2], and the
// chart ends on [3].
QJsonObject savedDaysFile(const QDate &start, const QList<QDate> &others, const std::function<QString(const QDate &)> &saved)
{
    ChartModel m = ChartModel::makeNew(start);
    m.items = {GanttItem::make(ItemKind::Task, start, 0)};
    const QString id = m.items[0].id.toString(QUuid::WithoutBraces).toUpper();
    QJsonObject json = FileFormat::projectToJson(ChartProject::make(m));
    QJsonArray sheets = json["sheets"].toArray();
    QJsonObject sheet = sheets.at(0).toObject(), chart = sheet["chart"].toObject();
    chart["projectStart"] = saved(start);
    chart["projectEnd"] = saved(others[3]);
    QJsonArray items = chart["items"].toArray();
    QJsonObject item = items.at(0).toObject();
    item["baselineStart"] = saved(others[1]);
    item["baselineFinish"] = saved(others[2]);
    items[0] = item;
    chart["items"] = items;
    chart["page"] = QJsonObject{{"date", "fixed"}, {"fixedDate", saved(others[0])}};
    chart["baselines"] = QJsonArray{
        QJsonObject{{"id", QUuid::createUuid().toString(QUuid::WithoutBraces)}, {"name", "Now"}},
        QJsonObject{{"id", QUuid::createUuid().toString(QUuid::WithoutBraces)},
                    {"name", "Earlier"},
                    {"items", QJsonArray{QJsonObject{{"id", id}, {"start", saved(others[0])}, {"finish", saved(others[2])}}}}}};
    sheet["chart"] = chart;
    sheets[0] = sheet;
    json["sheets"] = sheets;
    return json;
}

// The deadline tests' items, from kMonday, and a chart of them.
GanttItem deadlineItem(int startDay, int duration, int row = 0, ItemKind kind = ItemKind::Task)
{
    GanttItem it = GanttItem::make(kind, kMonday.addDays(startDay), row);
    it.duration = duration;
    return it;
}

ChartModel deadlineChart(const QVector<GanttItem> &items)
{
    ChartModel m = ChartModel::makeNew(kMonday);
    m.items = items;
    return m;
}

// The days a repeating item's occurrences start, from kMonday.
QList<int> repeatStarts(const ChartModel &m, const QUuid &id)
{
    QList<int> days;
    for (const GanttItem &it : m.occurrences(*m.find(id)))
        days << int(kMonday.daysTo(it.start));
    return days;
}

QJsonArray gitlabIssues()
{
    QFile f(QStringLiteral(GANTLETT_SAMPLES_DIR "/gitlab/issues.json"));
    if (!f.open(QIODevice::ReadOnly))
        qFatal("no samples/gitlab/issues.json");
    return QJsonDocument::fromJson(f.readAll()).array();
}

// The same with GitLab's tasks among them, two of which one of the issues holds.
GitLab::Fetched gitlabNested()
{
    QFile f(QStringLiteral(GANTLETT_SAMPLES_DIR "/gitlab/tasks.json"));
    if (!f.open(QIODevice::ReadOnly))
        qFatal("no samples/gitlab/tasks.json");
    const QJsonObject o = QJsonDocument::fromJson(f.readAll()).object();
    QJsonArray all = gitlabIssues();
    for (const QJsonValue &v : o[QStringLiteral("tasks")].toArray())
        all.append(v);
    GitLab::Fetched fetched = GitLab::Fetched::fromJson(all);
    for (GitLab::Issue &i : fetched.issues)
        if (i.isTask)
            i.parent = o[QStringLiteral("parents")][i.id].toString();
    return fetched;
}

// An empty chart connected to the project those issues are from.
ChartProject gitlabProject()
{
    ChartProject p = ChartProject::make(ChartModel::makeNew(kGitLabToday));
    Connection c;
    c.id = QUuid::createUuid();
    c.kind = GitLab::kKind;
    c.name = QStringLiteral("planner on gitlab.example.com");
    c.server = QStringLiteral("https://gitlab.example.com");
    c.project = QStringLiteral("7");
    p.connections = {c};
    return p;
}

// A task, a milestone, and a task with a colour of its own, settled into Classic.
ChartModel themedChart()
{
    ChartModel m = ChartModel::makeNew(kMonday);
    m.items.clear();
    GanttItem task = GanttItem::make(ItemKind::Task, kMonday, 0);
    task.name = QStringLiteral("Build");
    GanttItem milestone = GanttItem::make(ItemKind::Milestone, kMonday.addDays(12), 1);
    milestone.name = QStringLiteral("Launch");
    GanttItem custom = GanttItem::make(ItemKind::Task, kMonday, 2);
    custom.name = QStringLiteral("Brand");
    custom.themeColor = ThemeColor::custom();
    custom.color = QColor(0x12, 0x34, 0x56);
    m.items = {task, milestone, custom};
    Scheduler::normalize(m);
    return m;
}


// The label column's chart, the Mac's LabelColumnTests chart: a phase with two tasks and a
// milestone under it, a note, and a row holding two tasks.
ChartModel labelColumnChart()
{
    ChartModel m = ChartModel::makeNew(kMonday);
    m.items.clear();
    auto add = [&](ItemKind kind, const QString &name, int row, int startDay, int duration) -> GanttItem & {
        GanttItem it = GanttItem::make(kind, kMonday.addDays(startDay), row);
        it.name = name;
        it.duration = duration;
        m.items.push_back(it);
        return m.items.last();
    };
    const QUuid discovery = add(ItemKind::Summary, QStringLiteral("Discovery"), 0, 0, 19).id;
    GanttItem &interviews = add(ItemKind::Task, QStringLiteral("Stakeholder interviews"), 1, 0, 7);
    interviews.parent = discovery;
    interviews.percentComplete = 1.0;
    GanttItem &baseline = add(ItemKind::Task, QStringLiteral("Requirements baseline"), 2, 5, 10);
    baseline.parent = discovery;
    baseline.percentComplete = 0.8;
    add(ItemKind::Milestone, QStringLiteral("Signed off"), 3, 15, 0).parent = discovery;
    add(ItemKind::Text, QStringLiteral("A note"), 4, 2, 3);
    add(ItemKind::Task, QStringLiteral("Build B"), 5, 20, 3);
    add(ItemKind::Task, QStringLiteral("Build A"), 5, 16, 3);
    m.page.showsLabelColumn = true;
    Scheduler::normalize(m);
    return m;
}

GanttItem &labelColumnItem(ChartModel &m, const QString &name)
{
    return *std::find_if(m.items.begin(), m.items.end(), [&](const GanttItem &it) { return it.name == name; });
}

std::optional<LabelColumn::Layout> labelColumnOf(const ChartModel &m)
{
    return LabelColumn::layout(m, ChartMetrics::forModel(m));
}


// The Mac's PlanSummaryTests chart. From Monday 21 September 2026: Alice (full time) on
// Build, Monday to Friday, and on Review, Wednesday to Friday of the same week; a
// three-person team on Fit-out the week after; 16 hours of effort-driven Commissioning
// nobody is on yet; a phase; and Handover on the third Wednesday.
ChartModel summaryChart()
{
    ChartModel m = ChartModel::makeNew(kMonday);
    m.items.clear();
    const QUuid alice = m.addResource(QStringLiteral("Alice"));
    const QUuid team = m.addResource(QStringLiteral("Fit-out crew"));
    m.findResource(team)->availability = 3;
    auto make = [&](ItemKind kind, const char *name, int row, int start, int duration) {
        GanttItem it = GanttItem::make(kind, kMonday.addDays(start), row);
        it.name = QString::fromUtf8(name);
        it.duration = duration;
        return it;
    };
    GanttItem build = make(ItemKind::Task, "Build", 1, 0, 5);
    build.resourceIDs = {alice};
    GanttItem review = make(ItemKind::Task, "Review", 2, 2, 3);
    review.resourceIDs = {alice};
    GanttItem fitOut = make(ItemKind::Task, "Fit-out", 3, 7, 5);
    fitOut.resourceIDs = {team};
    GanttItem commissioning = make(ItemKind::Task, "Commissioning", 4, 14, 2);
    commissioning.allocatedHours = 16;
    m.items = {make(ItemKind::Summary, "Phase 1", 0, 0, 12), build, review, fitOut, commissioning,
               make(ItemKind::Milestone, "Handover", 5, 16, 0), make(ItemKind::Text, "A note", 6, 30, 3)};
    return m;
}

GanttItem reviewItem(ItemKind kind, const char *name, int row, int start, int days)
{
    GanttItem it = GanttItem::make(kind, kMonday.addDays(start), row);
    it.name = QString::fromUtf8(name);
    it.duration = days;
    return it;
}

// The Mac's DesignReviewTests chart: one of everything the review looks for.
ChartModel untidyChart()
{
    ChartModel m = ChartModel::makeNew(kMonday);
    m.items.clear();
    // A one-day task whose name goes beside it, straight into the next bar.
    const GanttItem rig = reviewItem(ItemKind::Task, "Commission the second test rig", 1, 14, 1);
    const GanttItem other = reviewItem(ItemKind::Task, "Other", 1, 16, 5);
    // A name kept inside a bar far too short for it.
    GanttItem squeezed = reviewItem(ItemKind::Task, "Regression suite for the planner", 2, 0, 1);
    squeezed.labelPosition = LabelPosition::Inside;
    // Two bars on top of each other.
    const GanttItem first = reviewItem(ItemKind::Task, "First", 4, 0, 5);
    const GanttItem second = reviewItem(ItemKind::Task, "Second", 4, 2, 5);
    // Three custom colours: one a hair off palette3, two not near anything.
    const QColor p3 = m.theme.palette[2];
    GanttItem nearly = reviewItem(ItemKind::Task, "Nearly", 5, 0, 10);
    nearly.themeColor = ThemeColor::custom();
    nearly.color = QColor::fromRgbF(p3.redF(), std::min(1.0f, p3.greenF() + 0.02f), p3.blueF());
    nearly.text.fontFamily = QStringLiteral("Georgia");
    GanttItem navy = reviewItem(ItemKind::Task, "Navy", 6, 0, 10);
    navy.themeColor = ThemeColor::custom();
    navy.color = QColor(0x12, 0x34, 0x56);
    navy.text.fontFamily = QStringLiteral("Courier New");
    GanttItem magenta = reviewItem(ItemKind::Task, "Magenta", 7, 0, 10);
    magenta.themeColor = ThemeColor::custom();
    magenta.color = QColor(0xFF, 0x00, 0xFF);
    // A note a long way from everything, below twelve empty rows.
    const GanttItem note = reviewItem(ItemKind::Text, "Stray note", 20, 60, 3);
    m.items = {rig, other, squeezed, first, second, nearly, navy, magenta, note};
    return m;
}

QVector<DesignReview::Finding> findingsOf(DesignReview::Kind kind, const DesignReview::Review &review)
{
    QVector<DesignReview::Finding> out;
    for (const auto &f : review.findings)
        if (f.kind == kind)
            out.push_back(f);
    return out;
}

QStringList namesOf(const DesignReview::Finding &f, const ChartModel &m)
{
    QStringList out;
    for (const QUuid &id : f.itemIDs)
        if (const GanttItem *it = m.find(id))
            out << it->name;
    return out;
}


GanttItem task(ChartModel &m, int startOffset, int duration, int row = 0)
{
    GanttItem it = GanttItem::make(ItemKind::Task, kMonday.addDays(startOffset), row);
    it.duration = duration;
    m.items.push_back(it);
    return it;
}

GanttItem summary(ChartModel &m, int row)
{
    const GanttItem it = GanttItem::make(ItemKind::Summary, kMonday, row);
    m.items.push_back(it);
    return it;
}

GanttItem child(ChartModel &m, const GanttItem &of, int startOffset, int duration, int row)
{
    const GanttItem it = task(m, startOffset, duration, row);
    m.items.last().parent = of.id;
    return it;
}

QString macInstant(const QDate &d)
{
    return QDateTime(d, QTime(0, 0), QTimeZone::LocalTime).toUTC().toString(Qt::ISODate);
}

QString sample() { return QStringLiteral(GANTLETT_SAMPLES_DIR "/Autonomous Vehicle Retrofit.gantt"); }

QJsonObject readJson(const QString &path)
{
    QFile f(path);
    if (!f.open(QIODevice::ReadOnly))
        return {};
    return QJsonDocument::fromJson(f.readAll()).object();
}

void link(ChartModel &m, const QUuid &a, const QUuid &b, DependencyType t = DependencyType::FinishToStart)
{
    m.dependencies.push_back(Dependency{QUuid::createUuid(), a, b, t});
}

// The Mac's SwimlaneTests chart, from kMonday: Design on rows 0-1 and Build on 2-4, each a
// swimlane, and a task in none on 5.
struct LaneChart {
    ChartModel m;
    QList<QUuid> ids;
};
LaneChart laneChart()
{
    LaneChart c{ChartModel::makeNew(kMonday), {}};
    c.m.items.clear();
    for (int i = 0; i < 6; ++i)
        c.ids << task(c.m, i, 5, i).id;
    c.m.swimlanes = {Swimlane::make(QStringLiteral("Design"), 0, 2, ThemeColor::palette(0)),
                     Swimlane::make(QStringLiteral("Build"), 2, 3, ThemeColor::palette(1))};
    return c;
}
using Spans = QVector<QPair<int, int>>;
Spans spans(const ChartModel &m)
{
    Spans out;
    for (const Swimlane &l : m.swimlanes)
        out.push_back({l.row, l.rows});
    return out;
}
QStringList laneNames(const ChartModel &m)
{
    QStringList out;
    for (const Swimlane &l : m.swimlanes)
        out << l.name;
    return out;
}
QList<int> rowsOf(const ChartModel &m, const QList<QUuid> &ids)
{
    QList<int> out;
    for (const QUuid &id : ids)
        out << m.find(id)->row;
    return out;
}
// Which swimlane each is in, "" for none.
QStringList lanesOf(const ChartModel &m, const QList<QUuid> &ids)
{
    QStringList out;
    for (const QUuid &id : ids) {
        const Swimlane *l = Swimlanes::at(m.swimlanes, m.find(id)->row);
        out << (l ? l->name : QString());
    }
    return out;
}
ChartModel movedByLanes(const ChartModel &base, const QUuid &id, int lanes, Grouping::Drop *drop)
{
    const QList<QUuid> led = Ops::withDescendants(base, {id});
    return Grouping::moved(base, Ops::moveSet(base, {id}), QSet<QUuid>(led.begin(), led.end()), {id}, id, 0, lanes, drop);
}
AI::ApplyResult applyJson(const QString &operations, const ChartModel &m)
{
    const QByteArray json = (QStringLiteral("{\"operations\":[") + operations + QStringLiteral("]}")).toUtf8();
    return AI::apply(AI::OperationBatch::fromJson(QJsonDocument::fromJson(json).object()).operations, m, AI::HandleTable(m));
}
// The Mac's BaselineTests' chart: "Build" planned for five days as "Kickoff", then replanned
// two days later as "Replan", which is the one compared.
const QDateTime kKickoffSet(QDate(2026, 9, 21), QTime(0, 0)), kReplanSet(QDate(2026, 10, 5), QTime(0, 0)),
    kThirdSet(QDate(2026, 10, 12), QTime(0, 0));
ChartModel replanned()
{
    ChartModel m = ChartModel::makeNew(kMonday);
    GanttItem build = GanttItem::make(ItemKind::Task, kMonday, 0);
    build.name = QStringLiteral("Build");
    build.duration = 5;
    GanttItem launch = GanttItem::make(ItemKind::Milestone, kMonday.addDays(10), 1);
    launch.name = QStringLiteral("Launch");
    launch.duration = 0;
    m.items = {build, launch};
    Baseline::add(m, QStringLiteral("Kickoff"), nullptr, kKickoffSet);
    m.items[0].start = kMonday.addDays(2);
    Baseline::add(m, QStringLiteral("Replan"), nullptr, kReplanSet);
    return m;
}
QStringList baselineNames(const ChartModel &m)
{
    QStringList out;
    for (const ChartBaseline &b : Baseline::all(m))
        out << b.name;
    return out;
}
QString comparedName(const ChartModel &m) { return Baseline::compared(m).value_or(ChartBaseline()).name; }
std::optional<int> finishVariance(const ChartModel &m, const QString &name = QStringLiteral("Build"))
{
    const auto v = Baseline::variance(itemNamed(m, name));
    return v ? std::optional(v->finish) : std::nullopt;
}
void compareNth(ChartModel &m, int n) { Baseline::compare(m, Baseline::all(m)[n].id); }
// The chart as read back once `change` has been made to its JSON.
ChartModel baselinesEdited(const ChartModel &m, const std::function<void(QJsonObject &)> &change)
{
    QJsonObject json = FileFormat::chartToJson(m);
    change(json);
    return *FileFormat::chartFromJson(json).chart;
}
int distinctRows(const ChartModel &m)
{
    QSet<int> rows;
    for (const GanttItem &it : m.items)
        rows.insert(it.row);
    return int(rows.size());
}
ChartModel savedAndRead(const ChartModel &m)
{
    return FileFormat::decode(FileFormat::encode(ChartProject::make(m)), QStringLiteral("test.gantt")).project->activeChart();
}


// The find and filter tests' chart (the Mac's FindAndFilterTests), row by row, with who's on
// it and what it's marked:
//
//     0  Decorating (summary)
//     1    Paint hall         Ana, Risk
//     2    Papier peint       Ben
//     3  Building (summary)
//     4    Kitchen (summary)
//     5      Paint kitchen    Ben
//     6      Fit units        Ana
//     8  Handover (milestone)
//
// Paint hall leads to Papier peint, and that to Fit units.
struct FilterChart {
    ChartModel m = ChartModel::makeNew(kMonday);
    QUuid ana, ben, risk;

    FilterChart()
    {
        m.items.clear();
        ana = m.addResource(QStringLiteral("Ana"));
        ben = m.addResource(QStringLiteral("Ben"));
        MarkerDefinition mark;
        mark.id = risk = QUuid::createUuid();
        mark.name = QStringLiteral("Risk");
        m.markers = {mark};
        const QUuid decorating = add("Decorating", ItemKind::Summary, 0, 5, 0);
        const QUuid hall = add("Paint hall", ItemKind::Task, 0, 5, 1, decorating, ana);
        const QUuid paper = add("Papier peint", ItemKind::Task, 5, 5, 2, decorating, ben);
        const QUuid building = add("Building", ItemKind::Summary, 0, 5, 3);
        const QUuid kitchen = add("Kitchen", ItemKind::Summary, 0, 5, 4, building);
        add("Paint kitchen", ItemKind::Task, 10, 5, 5, kitchen, ben);
        const QUuid units = add("Fit units", ItemKind::Task, 15, 5, 6, kitchen, ana);
        add("Handover", ItemKind::Milestone, 20, 0, 8);
        named("Paint hall").markers = {MarkerValue{risk, std::nullopt, {}}};
        m.dependencies = {Dependency{QUuid::createUuid(), hall, paper}, Dependency{QUuid::createUuid(), paper, units}};
        Scheduler::normalize(m);
    }

    QUuid add(const char *name, ItemKind kind, int start, int days, int row, const QUuid &parent = {}, const QUuid &by = {})
    {
        GanttItem it = GanttItem::make(kind, kMonday.addDays(start), row);
        it.name = QString::fromUtf8(name);
        it.duration = days;
        it.parent = parent;
        if (!by.isNull())
            it.resourceIDs = {by};
        m.items.push_back(it);
        return it.id;
    }
    GanttItem &named(const char *name)
    {
        return *std::find_if(m.items.begin(), m.items.end(), [&](const GanttItem &it) { return it.name == QString::fromUtf8(name); });
    }
    QUuid id(const char *name) { return named(name).id; }
    void filter(const std::function<void(ChartFilter &)> &choose)
    {
        ChartFilter f;
        choose(f);
        if (const auto r = ChartCommand::setFilter(f).run(m))
            m = r->chart;
    }
    void filterOff() { m = ChartCommand::setFilter(std::nullopt).run(m)->chart; }
    // The names in view, in the order they're read.
    QStringList seen() const { return seenIn(m); }
    static QStringList seenIn(const ChartModel &m)
    {
        const Folding folding = Folding::compute(m);
        QVector<GanttItem> items;
        for (const GanttItem &it : m.items)
            if (!folding.isHidden(it.id))
                items << it;
        std::stable_sort(items.begin(), items.end(), [](const GanttItem &a, const GanttItem &b) {
            return std::pair(a.row, a.start) < std::pair(b.row, b.start);
        });
        QStringList out;
        for (const GanttItem &it : items)
            out << it.name;
        return out;
    }
    QStringList seenSorted() const
    {
        QStringList out = seen();
        out.sort();
        return out;
    }
    QStringList found(const char *text) const
    {
        QStringList out;
        for (const QUuid &id : ChartFind::matches(QString::fromUtf8(text), m))
            out << m.find(id)->name;
        return out;
    }
    // In the chart's own order.
    QStringList matching() const
    {
        const QSet<QUuid> ids = m.matching(*m.filter);
        QStringList out;
        for (const GanttItem &it : m.items)
            if (ids.contains(it.id))
                out << it.name;
        return out;
    }
};

// The PowerPoint tests' charts (the Mac's PowerPointTests): three tasks and a milestone, linked,
// and nothing else.
GanttItem &slideItem(ChartModel &m, ItemKind kind, const QString &name, int row, int startDay, int days)
{
    GanttItem it = GanttItem::make(kind, kMonday.addDays(startDay), row);
    it.name = name;
    it.duration = days;
    m.items.push_back(it);
    return m.items.last();
}
const QString kLongName = QStringLiteral("A name far too long for its bar");
ChartModel plainSlideChart()
{
    ChartModel m = ChartModel::makeNew(kMonday);
    m.items.clear();
    slideItem(m, ItemKind::Task, QStringLiteral("Design"), 0, 0, 10);
    slideItem(m, ItemKind::Task, QStringLiteral("Build"), 1, 14, 10);
    slideItem(m, ItemKind::Task, kLongName, 2, 3, 1);
    slideItem(m, ItemKind::Milestone, QStringLiteral("Launch"), 3, 28, 0);
    link(m, m.items[0].id, m.items[1].id);
    m.resolveThemeColors();
    return m;
}
// One of everything the chart can draw.
ChartModel everythingChart(const ChartTheme &theme = ChartTheme::classic())
{
    ChartModel m = ChartModel::makeNew(kMonday);
    m.items.clear();
    GanttItem &box = slideItem(m, ItemKind::Box, QStringLiteral("Box"), 1, 0, 12);
    box.heightRows = 2;
    box.lineWeight = 1;
    box.gradient = BoxGradient{GanttItem::seededGradientColor(QColor(0xE3, 0xEC, 0xF7))};
    slideItem(m, ItemKind::Summary, QStringLiteral("Phase one"), 0, 0, 24);
    GanttItem &design = slideItem(m, ItemKind::Task, QStringLiteral("Design"), 1, 1, 10);
    design.percentComplete = 0.6;
    design.deadline = QDate(2026, 9, 25);
    slideItem(m, ItemKind::Task, QStringLiteral("Build & <test>"), 2, 12, 12).deadline = QDate(2026, 10, 20);
    slideItem(m, ItemKind::Task, QStringLiteral("Write the handbook"), 3, 12, 3);
    slideItem(m, ItemKind::Milestone, QStringLiteral("Launch"), 4, 26, 0);
    slideItem(m, ItemKind::Callout, QStringLiteral("Watch this"), 5, 2, 6);
    slideItem(m, ItemKind::TextBox, QStringLiteral("Two\nlines"), 5, 14, 6);
    slideItem(m, ItemKind::Text, QStringLiteral("Turned"), 6, 22, 5).rotation = -30;
    slideItem(m, ItemKind::Arrow, QStringLiteral("Onwards"), 6, 8, 6).rotation = 20;
    slideItem(m, ItemKind::Separator, QStringLiteral("Then"), 7, 0, 5);
    slideItem(m, ItemKind::TimeBar, QStringLiteral("Trade show"), 0, 20, 1);
    const QUuid ana = m.addResource(QStringLiteral("Ana Bell")), cam = m.addResource(QStringLiteral("Cam Lee"));
    m.items[2].resourceIDs = {ana, cam};
    m.items[3].resourceIDs = {ana};
    m.items[4].resourceIDs = {ana};
    m.setMarker(m.addMarker(MarkerKind::Level, QStringLiteral("Risk")), {m.items[3].id, m.items[5].id}, 2, std::nullopt, MarkerSetter::Assistant);
    link(m, m.items[2].id, m.items[3].id);
    link(m, m.items[3].id, m.items[4].id);
    link(m, m.items[3].id, m.items[5].id);
    m.swimlanes = {Swimlane::make(QStringLiteral("Engineering"), 0, 4, ThemeColor::palette(0)),
                   Swimlane::make(QStringLiteral("Marketing"), 4, 4, ThemeColor::palette(1))};
    Baseline::set(m);
    m.items[2].start = kMonday;
    m.items[3].start = kMonday.addDays(13);
    m.showsBaseline = m.showsCriticalPath = m.showsTimeline = m.showsResourceGraph = true;
    m.page.showsTitleBlock = true;
    m.page.title = QStringLiteral("Everything");
    m.page.subtitle = QStringLiteral("And the rest");
    m.applyTheme(theme);
    m.resolveThemeColors();
    return m;
}

// The slide, read back.
struct SlideXml {
    QDomDocument document;
    explicit SlideXml(const PptxPackage &package)
    {
        for (const PptxPackage::Part &part : package.parts())
            if (part.path == QLatin1String("ppt/slides/slide1.xml"))
                document.setContent(part.content);
    }
    explicit SlideXml(const ChartModel &m, const QList<QUuid> &ids = {}) : SlideXml(PptxChartRenderer::package(m, ids)) {}
    static QList<QDomElement> all(const QDomNode &in, const QString &tag)
    {
        QList<QDomElement> out;
        const QDomNodeList found = in.nodeType() == QDomNode::DocumentNode ? in.toDocument().elementsByTagName(tag) : in.toElement().elementsByTagName(tag);
        for (int i = 0; i < found.size(); ++i)
            out << found.at(i).toElement();
        return out;
    }
    QList<QDomElement> all(const QString &tag) const { return all(document, tag); }
    // Down through the first child of each name.
    static QDomElement at(const QDomElement &from, const QString &path)
    {
        QDomElement e = from;
        for (const QString &step : path.split(QLatin1Char('/')))
            e = e.firstChildElement(step);
        return e;
    }
    static QDomElement properties(const QDomElement &shape) { return shape.firstChildElement().firstChildElement(QStringLiteral("p:cNvPr")); }
    // Whatever is called `name`: a shape, a connector, or a group.
    QDomElement named(const QString &name, const QString &kind = {}) const
    {
        for (const QString &tag : {QStringLiteral("p:sp"), QStringLiteral("p:cxnSp"), QStringLiteral("p:grpSp")})
            if (kind.isEmpty() || tag == QStringLiteral("p:") + kind)
                for (const QDomElement &e : all(tag))
                    if (properties(e).attribute(QStringLiteral("name")) == name)
                        return e;
        return {};
    }
    static QString text(const QDomElement &shape)
    {
        QString out;
        for (const QDomElement &t : all(shape, QStringLiteral("a:t")))
            out += t.text();
        return out;
    }
    static QString preset(const QDomElement &shape) { return at(shape, QStringLiteral("p:spPr/a:prstGeom")).attribute(QStringLiteral("prst")); }
    static QDomElement transform(const QDomElement &shape)
    {
        return at(shape, shape.tagName() == QLatin1String("p:grpSp") ? QStringLiteral("p:grpSpPr/a:xfrm") : QStringLiteral("p:spPr/a:xfrm"));
    }
    // In points on the slide.
    static QRectF frame(const QDomElement &shape)
    {
        const QDomElement x = transform(shape), off = x.firstChildElement(QStringLiteral("a:off")), ext = x.firstChildElement(QStringLiteral("a:ext"));
        const auto points = [](const QDomElement &e, const char *name) { return e.attribute(QLatin1String(name), QStringLiteral("nan")).toDouble() / 12700; };
        return QRectF(points(off, "x"), points(off, "y"), points(ext, "cx"), points(ext, "cy"));
    }
};
// Where the picture draws `r`, on the slide.
QRectF onSlide(const QRectF &r, const ChartModel &m)
{
    const SlideFrame frame = m.page.slideFrame == SlideFrame::None ? SlideFrame::Widescreen : m.page.slideFrame;
    const QRectF crop = ChartPicture::framed(ChartPicture::make(m).content, frame);
    const double scale = SlideFrames::slideSize(frame).width() / crop.width();
    return QRectF((r.topLeft() - crop.topLeft()) * scale, r.size() * scale);
}
bool isNear(const QRectF &a, const QRectF &b, double gap = 0.02)
{
    return std::abs(a.left() - b.left()) < gap && std::abs(a.top() - b.top()) < gap && std::abs(a.width() - b.width()) < gap
        && std::abs(a.height() - b.height()) < gap;
}
} // namespace

class TestModel : public QObject
{
    Q_OBJECT
private slots:
    void newProjectStartsOnMonday()
    {
        const ChartModel m = ChartModel::makeNew(QDate(2026, 9, 24)); // Thursday
        QCOMPARE(m.projectStart, kMonday);
        QCOMPARE(m.projectEnd, kMonday.addMonths(3));
        QCOMPARE(ChartModel::makeNew(kMonday).projectStart, kMonday);
    }

    void finishToStartPushesSuccessor()
    {
        ChartModel m = ChartModel::makeNew(kMonday);
        const auto a = task(m, 0, 5), b = task(m, 2, 3);
        link(m, a.id, b.id);
        Scheduler::normalize(m);
        QCOMPARE(m.find(b.id)->start, kMonday.addDays(5));
    }

    void relationshipsAreFloorsNotTies()
    {
        ChartModel m = ChartModel::makeNew(kMonday);
        const auto a = task(m, 0, 5), b = task(m, 10, 3);
        link(m, a.id, b.id);
        Scheduler::normalize(m);
        QCOMPARE(m.find(b.id)->start, kMonday.addDays(10)); // slack survives
        m.find(a.id)->start = kMonday.addDays(-3);
        Scheduler::normalize(m);
        QCOMPARE(m.find(b.id)->start, kMonday.addDays(10)); // never pulled earlier
    }

    void allFourTypes()
    {
        ChartModel m = ChartModel::makeNew(kMonday);
        const auto a = task(m, 4, 6);
        const auto ss = task(m, 0, 2, 1), ff = task(m, 0, 2, 2), sf = task(m, 0, 2, 3);
        link(m, a.id, ss.id, DependencyType::StartToStart);
        link(m, a.id, ff.id, DependencyType::FinishToFinish);
        link(m, a.id, sf.id, DependencyType::StartToFinish);
        Scheduler::normalize(m);
        QCOMPARE(m.find(ss.id)->start, kMonday.addDays(4));
        QCOMPARE(m.find(ff.id)->finish(), kMonday.addDays(10));
        QCOMPARE(m.find(sf.id)->finish(), kMonday.addDays(4));
    }

    // A link's lag is the working-day gap the chart shows, so a drag changes it; setting it
    // moves the successor to exactly that gap, earlier or later, onto a working day, and what
    // follows the successor moves with it. The Mac's lagIsTheWorkingDayGap pins the same case.
    // v0.69: the chart's holidays are nobody's working days, so a lag skips them as it skips a
    // weekend. The Mac's lagSkipsHolidays pins the same case.
    void lagSkipsHolidays()
    {
        ChartModel m = ChartModel::makeNew(kMonday);
        const auto a = task(m, 0, 3), b = task(m, 7, 2, 1);
        link(m, a.id, b.id);
        Scheduler::normalize(m);
        const QUuid ab = m.dependencies[0].id;
        QCOMPARE(m.lagDays(*m.findDependency(ab)), std::optional<int>(2)); // Thursday and Friday
        m.setHolidays({{kMonday.addDays(4), QStringLiteral("Friday off")}});
        QCOMPARE(m.lagDays(*m.findDependency(ab)), std::optional<int>(1));
        m.setHolidays({{kMonday.addDays(4), QStringLiteral("Friday off")}, {kMonday.addDays(3), QStringLiteral("Thursday off")}});
        QCOMPARE(m.lagDays(*m.findDependency(ab)), std::optional<int>(0));
        m.setDependencyLag(ab, 1);
        QCOMPARE(m.find(b.id)->start, kMonday.addDays(8)); // Tuesday: only Monday counts
    }

    void lagIsTheWorkingDayGap()
    {
        ChartModel m = ChartModel::makeNew(kMonday);
        const auto a = task(m, 0, 5), b = task(m, 7, 3, 1), c = task(m, 0, 2, 2);
        link(m, a.id, b.id);
        link(m, a.id, c.id, DependencyType::FinishToFinish);
        Scheduler::normalize(m);
        const QUuid ab = m.dependencies[0].id, ac = m.dependencies[1].id;
        QCOMPARE(m.lagDays(*m.findDependency(ab)), std::optional<int>(0)); // Friday finish, Monday start
        QCOMPARE(m.lagDays(*m.findDependency(ac)), std::optional<int>(0)); // pushed to finish with it

        m.find(b.id)->start = kMonday.addDays(9); // the Wednesday
        QCOMPARE(m.lagDays(*m.findDependency(ab)), std::optional<int>(2));

        const auto d = task(m, 14, 1, 3);
        link(m, b.id, d.id);
        Scheduler::normalize(m);
        QVERIFY(m.setDependencyLag(ab, 1));
        Scheduler::normalize(m);
        QCOMPARE(m.find(b.id)->start, kMonday.addDays(8));  // Tuesday: Monday lies between
        QCOMPARE(m.find(d.id)->start, kMonday.addDays(13)); // carried along, as a drag carries it
        QVERIFY(m.setDependencyLag(ab, 0));
        Scheduler::normalize(m);
        QCOMPARE(m.find(b.id)->start, kMonday.addDays(7)); // Monday, not the Saturday
        QVERIFY(!m.setDependencyLag(ab, -3));
        QCOMPARE(m.find(b.id)->start, kMonday.addDays(7)); // no lead
        QVERIFY(m.setDependencyLag(ac, 2));
        Scheduler::normalize(m);
        QCOMPARE(m.find(c.id)->finish(), kMonday.addDays(9)); // finishes Tuesday, two working days on
        QCOMPARE(m.lagDays(*m.findDependency(ac)), std::optional<int>(2));
    }

    void lengtheningMovesOnlyFinishDrivenSuccessors()
    {
        ChartModel m = ChartModel::makeNew(kMonday);
        const auto a = task(m, 0, 5), fs = task(m, 5, 2, 1), ss = task(m, 0, 2, 2);
        link(m, a.id, fs.id);
        link(m, a.id, ss.id, DependencyType::StartToStart);
        Scheduler::normalize(m);
        m.find(a.id)->duration = 8;
        Scheduler::normalize(m);
        QCOMPARE(m.find(fs.id)->start, kMonday.addDays(8));
        QCOMPARE(m.find(ss.id)->start, kMonday);
    }

    void chainSettlesInOnePass()
    {
        ChartModel m = ChartModel::makeNew(kMonday);
        const auto a = task(m, 0, 3), b = task(m, 0, 3), c = task(m, 0, 3);
        link(m, b.id, c.id); // deliberately listed out of order
        link(m, a.id, b.id);
        Scheduler::normalize(m);
        QCOMPARE(m.find(c.id)->start, kMonday.addDays(6));
    }

    void cyclesAndDuplicatesRejected()
    {
        ChartModel m = ChartModel::makeNew(kMonday);
        const auto a = task(m, 0, 3), b = task(m, 3, 3), c = task(m, 6, 3);
        link(m, a.id, b.id);
        link(m, b.id, c.id);
        QVERIFY(!Scheduler::connectionProblem(m, c.id, a.id).isEmpty());
        QVERIFY(!Scheduler::connectionProblem(m, a.id, b.id).isEmpty());
        QVERIFY(!Scheduler::connectionProblem(m, a.id, a.id).isEmpty());
        QVERIFY(Scheduler::connectionProblem(m, a.id, c.id).isEmpty());
        QVERIFY(Scheduler::connectionProblem(m, b.id, a.id).isEmpty() == false); // b->a closes a cycle
    }

    void summaryRollupAndGrouping()
    {
        ChartModel m = ChartModel::makeNew(kMonday);
        const auto a = task(m, 2, 4, 0), b = task(m, 8, 2, 1);
        m.find(a.id)->percentComplete = 1.0;
        const QUuid s = Ops::group(m, {a.id, b.id});
        QVERIFY(!s.isNull());
        Scheduler::normalize(m);
        const GanttItem *sum = m.find(s);
        QCOMPARE(sum->start, kMonday.addDays(2));
        QCOMPARE(sum->finish(), kMonday.addDays(10));
        QCOMPARE(sum->row, 0);
        QCOMPARE(m.find(a.id)->row, 1); // a row was inserted above the members
        QVERIFY(qAbs(sum->percentComplete - 4.0 / 6.0) < 1e-9);

        Ops::ungroup(m, s);
        QVERIFY(!m.find(s));
        QVERIFY(m.find(a.id)->parent.isNull());
    }

    void summariesNeverTakeRelationships()
    {
        ChartModel m = ChartModel::makeNew(kMonday);
        const auto a = task(m, 0, 3), b = task(m, 3, 3);
        const QUuid s = Ops::group(m, {a.id, b.id});
        QVERIFY(!Scheduler::connectionProblem(m, s, a.id).isEmpty());
        link(m, s, a.id);
        Scheduler::normalize(m);
        QVERIFY(m.dependencies.isEmpty());
    }

    void deletingSummaryOrphansChildren()
    {
        ChartModel m = ChartModel::makeNew(kMonday);
        const auto a = task(m, 0, 3), b = task(m, 3, 3);
        const QUuid s = Ops::group(m, {a.id, b.id});
        Ops::deleteItems(m, {s});
        QCOMPARE(m.items.size(), 2);
        QVERIFY(m.find(a.id)->parent.isNull());
    }

    void moveSetCarriesChainAndDescendants()
    {
        ChartModel m = ChartModel::makeNew(kMonday);
        const auto a = task(m, 0, 3), b = task(m, 3, 3), c = task(m, 10, 3), lone = task(m, 0, 1);
        link(m, a.id, b.id);
        link(m, c.id, b.id);
        const QSet<QUuid> set = Ops::moveSet(m, {b.id});
        QCOMPARE(set, (QSet<QUuid>{a.id, b.id, c.id}));
        QVERIFY(!set.contains(lone.id));
    }

    // v0.74: a drag carries what's linked along in time, but not up or down the rows.
    void linkedTasksKeepTheirRows()
    {
        ChartModel m = ChartModel::makeNew(kMonday);
        const auto a = task(m, 0, 3, 1), b = task(m, 3, 3, 2);
        link(m, a.id, b.id);
        Ops::moveSelection(m, {b.id}, 4, 3);
        QCOMPARE(m.find(b.id)->row, 5);
        QCOMPARE(m.find(b.id)->start, kMonday.addDays(7));
        QCOMPARE(m.find(a.id)->row, 1);
        QCOMPARE(m.find(a.id)->start, kMonday.addDays(4));
    }

    // v0.74: a summary holds its own rows, its children's, and the empty ones between them.
    void groupsHoldRows()
    {
        ChartModel m = ChartModel::makeNew(kMonday);
        const auto s = summary(m, 1), a = child(m, s, 0, 3, 2), b = child(m, s, 3, 3, 5);
        task(m, 0, 2, 3); // an outsider among them
        QCOMPARE(Grouping::rows(m, s.id), (QSet<int>{1, 2, 4, 5}));
        QCOMPARE(Grouping::rows(m, s.id, true), (QSet<int>{1, 2, 4, 5, 6}));
        const auto below = task(m, 0, 2, 6);
        QCOMPARE(Grouping::rows(m, s.id, true), (QSet<int>{1, 2, 4, 5}));
        QCOMPARE(Grouping::region(m, ChartMetrics::forModel(m), s.id).size(), 2);
        Q_UNUSED(a) Q_UNUSED(b) Q_UNUSED(below)
    }

    // v0.74: landing in a group's region joins it, opening a gap; landing clear of it leaves.
    void dragsJoinAndLeaveGroups()
    {
        ChartModel base = ChartModel::makeNew(kMonday);
        const auto s = summary(base, 0), a = child(base, s, 0, 5, 1), b = child(base, s, 5, 5, 2);
        const auto loose = task(base, 2, 3, 6), under = task(base, 2, 3, 3);
        Scheduler::normalize(base);
        auto drag = [&](const QUuid &id, int days, int rows, ChartModel *out = nullptr) {
            ChartModel m = base;
            Ops::moveSelection(m, {id}, days, rows);
            const Grouping::Drop d = Grouping::land(base, m, id, {id});
            Scheduler::normalize(m);
            if (out)
                *out = m;
            return d;
        };
        ChartModel m;
        // Onto b's row: in, on that row, with b and everything below moved down one.
        Grouping::Drop d = drag(loose.id, 0, -4, &m);
        QVERIFY(d.changes);
        QCOMPARE(d.to, s.id);
        QCOMPARE(m.find(loose.id)->parent, s.id);
        QCOMPARE(m.find(loose.id)->row, 2);
        QCOMPARE(m.find(a.id)->row, 1);
        QCOMPARE(m.find(b.id)->row, 3);
        QCOMPARE(m.find(under.id)->row, 4);
        // Onto the bar itself: just beneath it.
        drag(loose.id, 0, -6, &m);
        QCOMPARE(m.find(loose.id)->parent, s.id);
        QCOMPARE(m.find(s.id)->row, 0);
        QCOMPARE(m.find(loose.id)->row, 1);
        QCOMPARE(m.find(a.id)->row, 2);
        // The row decides, not the time: a task from a later phase joins as readily.
        QCOMPARE(drag(loose.id, 60, -4, &m).to, s.id);
        QCOMPARE(m.find(s.id)->finish(), m.find(loose.id)->finish());
        // A child reordered, or moved however far in time, stays; clear of the rows it leaves.
        QVERIFY(!drag(b.id, 0, -1).changes);
        QVERIFY(!drag(b.id, 90, 0).changes);
        d = drag(b.id, 0, 3, &m);
        QVERIFY(d.changes && d.to.isNull());
        QCOMPARE(d.from, s.id);
        QVERIFY(m.find(b.id)->parent.isNull());
        QCOMPARE(m.find(s.id)->finish(), m.find(a.id)->finish());
        // A summary's place doesn't change by dragging.
        QVERIFY(!drag(s.id, 0, 4).changes);
    }

    // Two groups drawn side by side on the same rows: the nearer in time takes it.
    void dragsChooseTheNearerOfGroupsOnARow()
    {
        ChartModel base = ChartModel::makeNew(kMonday);
        const auto early = summary(base, 0), late = summary(base, 0);
        child(base, early, 0, 5, 1);
        child(base, late, 40, 5, 1);
        const auto x = task(base, 8, 3, 5), y = task(base, 33, 3, 6);
        Scheduler::normalize(base);
        auto to = [&](const QUuid &id, int rows) {
            ChartModel m = base;
            Ops::moveSelection(m, {id}, 0, rows);
            return Grouping::land(base, m, id, {id}).to;
        };
        QCOMPARE(to(x.id, -4), early.id);
        QCOMPARE(to(y.id, -5), late.id);
    }

    void dragsChooseTheInnermostGroup()
    {
        ChartModel base = ChartModel::makeNew(kMonday);
        const auto outer = summary(base, 0);
        const auto direct = child(base, outer, 0, 20, 1);
        auto inner = summary(base, 2);
        base.find(inner.id)->parent = outer.id;
        const auto deep = child(base, inner, 0, 5, 3), deeper = child(base, inner, 2, 5, 4);
        const auto last = child(base, outer, 0, 5, 5);
        const auto loose = task(base, 2, 3, 9);
        Scheduler::normalize(base);
        auto to = [&](const QUuid &id, int rows) {
            ChartModel m = base;
            Ops::moveSelection(m, {id}, 0, rows);
            return Grouping::land(base, m, id, {id});
        };
        QCOMPARE(to(loose.id, -6).to, inner.id);  // row 3
        QCOMPARE(to(loose.id, -8).to, outer.id);  // row 1
        QCOMPARE(to(direct.id, 2).to, inner.id);  // into the group inside its own
        QCOMPARE(to(deep.id, 2).to, outer.id);    // out of the inner, still in the outer
        QVERIFY(to(deep.id, 6).to.isNull());      // clear of both
        QVERIFY(!to(last.id, 1).changes);         // the row below the last is still the group's
        Q_UNUSED(deeper)
    }

    // Several dragged together all go where the one held goes; a gap opens for them all.
    void dragsTakeTheSelectionIntoAGroup()
    {
        ChartModel base = ChartModel::makeNew(kMonday);
        const auto s = summary(base, 0), a = child(base, s, 0, 5, 1), b = child(base, s, 0, 5, 2);
        const auto x = task(base, 0, 3, 6), y = task(base, 1, 3, 7);
        // A note glued to b follows it rather than being moved a second time by the gap.
        GanttItem note = GanttItem::make(ItemKind::Text, kMonday, 2);
        note.anchorItem = b.id;
        note.anchorOffset = QPointF(0, 10);
        base.items.push_back(note);
        Scheduler::normalize(base);
        ChartModel m = base;
        Ops::moveSelection(m, {x.id, y.id}, 0, -4);
        Grouping::land(base, m, x.id, {x.id, y.id});
        Anchors::settle(m, base);
        QCOMPARE(m.find(x.id)->parent, s.id);
        QCOMPARE(m.find(y.id)->parent, s.id);
        QCOMPARE(m.find(a.id)->row, 1);
        QCOMPARE(m.find(x.id)->row, 2);
        QCOMPARE(m.find(y.id)->row, 3);
        QCOMPARE(m.find(b.id)->row, 4);
        QCOMPARE(m.find(note.id)->anchorOffset, QPointF(0, 10));
    }

    // v0.76: collapsing folds rows out of the page without changing any object's row.
    void collapsingFoldsRows()
    {
        ChartModel m = ChartModel::makeNew(kMonday);
        const auto s = summary(m, 1), a = child(m, s, 0, 3, 2), b = child(m, s, 3, 3, 4);
        const auto outsider = task(m, 0, 2, 3), below = task(m, 0, 2, 5);
        GanttItem note = GanttItem::make(ItemKind::Text, kMonday, 9);
        note.anchorItem = a.id;
        GanttItem box = GanttItem::make(ItemKind::Box, kMonday, 4);
        box.heightRows = 1;
        // Loose notes: inside the group's rows and dates, off to its side, and by the outsider.
        const GanttItem inside = GanttItem::make(ItemKind::Text, kMonday.addDays(1), 2);
        const GanttItem beside = GanttItem::make(ItemKind::TextBox, kMonday.addDays(30), 3);
        const GanttItem byOutsider = GanttItem::make(ItemKind::Text, kMonday.addDays(1), 3);
        m.items << note << box << inside << beside << byOutsider;
        link(m, a.id, b.id);
        link(m, b.id, below.id);
        Scheduler::normalize(m);
        const ChartMetrics open = ChartMetrics::forModel(m);
        QVERIFY(open.folding.isEmpty());

        Ops::setCollapsed(m, {s.id}, true);
        const ChartMetrics cm = ChartMetrics::forModel(m);
        for (const QUuid &id : {a.id, b.id, note.id, box.id, inside.id})
            QVERIFY(cm.folding.isHidden(id));
        QVERIFY(!cm.folding.isHidden(beside.id) && !cm.folding.isHidden(byOutsider.id));
        QCOMPARE(cm.folding.rows, (QList<int>{2, 4})); // the outsider keeps row 3 open
        QCOMPARE(m.find(b.id)->row, 4);
        QCOMPARE(cm.yForRow(3), open.yForRow(2));
        QCOMPARE(cm.yForRow(5), open.yForRow(3));
        QCOMPARE(cm.rowAt(open.yForRow(3.5)), 5.5);
        for (double row : {0.25, 1.5, 3.75, 5.0, 7.5})
            QCOMPARE(cm.rowAt(cm.yForRow(row)), row);
        // A hidden object is measured on its summary's row, on its own days, so a link to it
        // still meets the page there; one wholly inside goes.
        QCOMPARE(Geometry::frame(*m.find(b.id), cm).center().y(), Geometry::frame(*m.find(s.id), cm).center().y());
        QCOMPARE(Geometry::frame(*m.find(b.id), cm).left(), cm.xForDate(m.find(b.id)->start));
        QVERIFY(!cm.folding.showsLink(m.dependencies[0]));
        QVERIFY(cm.folding.showsLink(m.dependencies[1]));

        Ops::setCollapsed(m, {s.id}, false);
        QCOMPARE(ChartMetrics::forModel(m).yForRow(5), open.yForRow(5));
        // Left with nothing in it, it opens.
        Ops::setCollapsed(m, {s.id}, true);
        Ops::setParent(m, a.id, {});
        Ops::setParent(m, b.id, {});
        Scheduler::normalize(m);
        QVERIFY(!m.find(s.id)->isCollapsed);
        QVERIFY(!Ops::canCollapse(m, s.id));
        Q_UNUSED(outsider)
    }

    // The outermost collapsed summary stands for everything beneath it, and opening it leaves
    // one inside it as it was.
    void collapsedGroupsNest()
    {
        ChartModel m = ChartModel::makeNew(kMonday);
        const auto outer = summary(m, 0), inner = summary(m, 1);
        m.find(inner.id)->parent = outer.id;
        const auto a = child(m, inner, 0, 3, 2), after = task(m, 0, 3, 3);
        Ops::setCollapsed(m, Ops::collapsible(m), true);
        Folding f = Folding::compute(m);
        QCOMPARE(f.hiddenIn.value(a.id), outer.id);
        QCOMPARE(f.hiddenIn.value(inner.id), outer.id);
        QCOMPARE(f.rows, (QList<int>{1, 2}));
        Ops::setCollapsed(m, {outer.id}, false);
        f = Folding::compute(m);
        QVERIFY(!f.isHidden(inner.id));
        QCOMPARE(f.hiddenIn.value(a.id), inner.id);
        QCOMPARE(f.rows, (QList<int>{2}));
        Q_UNUSED(after)
    }

    // v0.79: the whole chart opened to one depth.
    void outlineLevels()
    {
        ChartModel m = ChartModel::makeNew(kMonday);
        m.items.clear();
        QCOMPARE(Ops::outlineLevels(m), 1);
        const auto outer = summary(m, 0), inner = summary(m, 1);
        m.find(inner.id)->parent = outer.id;
        const auto a = child(m, inner, 0, 3, 2), b = child(m, outer, 0, 3, 3);
        const auto other = summary(m, 4), c = child(m, other, 0, 3, 5), loose = task(m, 0, 3, 6);
        const auto empty = summary(m, 7); // holds nothing, so it's no level and never closes
        auto seen = [&] {
            const Folding f = Folding::compute(m);
            QList<QUuid> out;
            for (const GanttItem &it : m.items)
                if (!f.isHidden(it.id))
                    out << it.id;
            return out;
        };
        QCOMPARE(Ops::outlineLevels(m), 3);
        QCOMPARE(Ops::outlineLevel(m), 3);
        Ops::setOutlineLevel(m, 1);
        QCOMPARE(seen(), (QList<QUuid>{outer.id, other.id, loose.id, empty.id}));
        QCOMPARE(Ops::outlineLevel(m), 1);
        Ops::setOutlineLevel(m, 2);
        QCOMPARE(seen(), (QList<QUuid>{outer.id, inner.id, b.id, other.id, c.id, loose.id, empty.id}));
        QCOMPARE(Ops::outlineLevel(m), 2);
        QVERIFY(!m.find(empty.id)->isCollapsed);

        // Opened by hand from level 1, a phase shows just the level beneath it, and the chart
        // is at no one level.
        Ops::setOutlineLevel(m, 1);
        Ops::setCollapsed(m, {outer.id}, false);
        QCOMPARE(seen(), (QList<QUuid>{outer.id, inner.id, b.id, other.id, loose.id, empty.id}));
        QCOMPARE(Ops::outlineLevel(m), 0);
        // What's out of sight doesn't count: this looks like level 1, so it is.
        Ops::setCollapsed(m, {outer.id}, true);
        Ops::setCollapsed(m, {inner.id}, false);
        QCOMPARE(Ops::outlineLevel(m), 1);
        Ops::setOutlineLevel(m, 3);
        QCOMPARE(Ops::outlineLevel(m), 3);
        QVERIFY(seen().contains(a.id));
    }

    // Moving counts rows as seen: a collapsed phase carries its rows past what it passes, and
    // a task passes over a collapsed phase rather than into it.
    void movingPastCollapsedGroups()
    {
        ChartModel base = ChartModel::makeNew(kMonday);
        const auto s = summary(base, 0), a = child(base, s, 0, 3, 1), b = child(base, s, 3, 3, 2);
        const auto x = task(base, 0, 3, 3), y = task(base, 0, 3, 4), z = task(base, 0, 3, 5);
        Ops::setCollapsed(base, {s.id}, true);
        Scheduler::normalize(base);
        Grouping::Drop drop;
        auto move = [&](const QUuid &id, int lanes) {
            const QList<QUuid> led = Ops::withDescendants(base, {id});
            return Grouping::moved(base, Ops::moveSet(base, {id}), QSet<QUuid>(led.begin(), led.end()), {id}, id, 0, lanes, &drop);
        };
        auto rows = [](const ChartModel &m, const QList<QUuid> &ids) {
            QList<int> out;
            for (const QUuid &id : ids)
                out << m.find(id)->row;
            return out;
        };
        // Onto y's row, two rows down as seen. Its own two rows go with it, just beneath, and
        // z, below them, is still below.
        ChartModel m = move(s.id, 2);
        QCOMPARE(rows(m, {x.id, s.id, y.id, a.id, b.id, z.id}), (QList<int>{1, 2, 2, 3, 4, 5}));
        QVERIFY(!drop.changes);
        Ops::setCollapsed(m, {s.id}, false);
        QCOMPARE(rows(m, {a.id, b.id, z.id}), (QList<int>{3, 4, 5}));
        // In time alone, nothing's row changes.
        QCOMPARE(rows(move(s.id, 0), {s.id, a.id, b.id, x.id}), (QList<int>{0, 1, 2, 3}));
        // Up one from just below: onto the bar, so into the group, and out of sight.
        m = move(x.id, -1);
        QCOMPARE(drop.to, s.id);
        QCOMPARE(m.find(x.id)->parent, s.id);
        QVERIFY(Folding::compute(m).isHidden(x.id));
        // One below the bar isn't the group's while it's collapsed.
        m = move(y.id, -1);
        QVERIFY(!drop.changes);
        QCOMPARE(m.find(y.id)->row, 3);
    }

    void collapsedIsSaved()
    {
        ChartModel m = ChartModel::makeNew(kMonday);
        const auto s = summary(m, 0), a = child(m, s, 0, 3, 1);
        Scheduler::normalize(m);
        QTemporaryDir dir;
        const QString path = dir.filePath(QStringLiteral("c.gantt"));
        auto roundTrip = [&](QByteArray *text) {
            if (const QString error = FileFormat::save(path, ChartProject::make(m)); !error.isEmpty())
                qWarning() << error;
            QFile f(path);
            if (f.open(QIODevice::ReadOnly))
                *text = f.readAll();
            return FileFormat::load(path).project->activeChart();
        };
        QByteArray text;
        QVERIFY(!roundTrip(&text).find(s.id)->isCollapsed);
        QVERIFY(!text.contains("collapsed")); // written only when used
        Ops::setCollapsed(m, {s.id}, true);
        ChartModel back = roundTrip(&text);
        QVERIFY(back.find(s.id)->isCollapsed);
        m = back;
        Ops::setCollapsed(m, {s.id}, false);
        QVERIFY(!roundTrip(&text).find(s.id)->isCollapsed);
        QVERIFY(!text.contains("collapsed"));
        Q_UNUSED(a)
    }

    // v0.74: Tab and Shift+Tab.
    void indentsAndOutdents()
    {
        ChartModel m = ChartModel::makeNew(kMonday);
        const auto first = task(m, 0, 2, 0);
        const auto s = summary(m, 1), a = child(m, s, 0, 5, 2);
        const auto b = task(m, 5, 5, 3), c = task(m, 6, 5, 4), after = task(m, 0, 2, 5);
        QVERIFY(!Ops::canIndent(m, {first.id})); // nothing above it
        QVERIFY(!Ops::canOutdent(m, {b.id}));
        QCOMPARE(Ops::indent(m, {b.id, c.id}), QList<QUuid>{s.id});
        QCOMPARE(m.find(b.id)->parent, s.id);
        QCOMPARE(m.find(c.id)->parent, s.id);
        QCOMPARE(m.find(b.id)->row, 3); // stays on its row
        // The last child leaves where it stands; one from the middle goes to just below the
        // rest, and what's under the group doesn't move.
        ChartModel last = m;
        Ops::outdent(last, {c.id});
        QVERIFY(last.find(c.id)->parent.isNull());
        QCOMPARE(last.find(c.id)->row, 4);
        Ops::outdent(m, {a.id});
        QVERIFY(m.find(a.id)->parent.isNull());
        QCOMPARE(m.find(b.id)->row, 2);
        QCOMPARE(m.find(c.id)->row, 3);
        QCOMPARE(m.find(a.id)->row, 4);
        QCOMPARE(m.find(after.id)->row, 5);
        // A summary indents with its children, into the summary above at its own level, and
        // comes back out a level at a time.
        const auto t = summary(m, 6), inside = child(m, t, 0, 3, 7);
        Ops::indent(m, {t.id, inside.id});
        QCOMPARE(m.find(t.id)->parent, s.id);
        QCOMPARE(m.find(inside.id)->parent, t.id);
        Ops::outdent(m, {inside.id});
        QCOMPARE(m.find(inside.id)->parent, s.id);
        Ops::outdent(m, {inside.id});
        QVERIFY(m.find(inside.id)->parent.isNull());
    }

    void uniqueNames()
    {
        ChartModel m = ChartModel::makeNew(kMonday);
        QCOMPARE(Ops::uniqueName(m, ItemKind::Task), QStringLiteral("Task"));
        task(m, 0, 1).name;
        m.items.last().name = QStringLiteral("Task");
        QCOMPARE(Ops::uniqueName(m, ItemKind::Task), QStringLiteral("Task-1"));
        m.items.push_back(GanttItem::make(ItemKind::Task, kMonday, 0));
        m.items.last().name = QStringLiteral("Task-1");
        QCOMPARE(Ops::uniqueName(m, ItemKind::Task), QStringLiteral("Task-2"));
        QCOMPARE(Ops::uniqueName(m, ItemKind::TimeBar), QStringLiteral("Time Bar"));
    }

    void extendBoundsGrowsProject()
    {
        ChartModel m = ChartModel::makeNew(kMonday);
        task(m, -10, 3);
        task(m, 200, 5);
        Ops::extendBounds(m);
        QCOMPARE(m.projectStart, kMonday.addDays(-10));
        QCOMPARE(m.projectEnd, kMonday.addDays(205));
    }

    void fileRoundTrip()
    {
        ChartModel m = ChartModel::makeNew(kMonday);
        const auto a = task(m, 0, 5);
        const auto b = task(m, 6, 2, 1);
        link(m, a.id, b.id, DependencyType::FinishToFinish);
        GanttItem text = GanttItem::make(ItemKind::Text, kMonday, 3);
        text.rotation = 30;
        text.text.fontFamily = QStringLiteral("Serif");
        text.text.typeface = QStringLiteral("Bold");
        text.text.pointSize = 22;
        text.text.textColor = QColor(Qt::red);
        text.text.hAlign = HAlign::Right;
        text.name = QStringLiteral("Line one\nLine two");
        m.items.push_back(text);
        m.zoom = 0.5;
        m.rowScale = 1.5;
        Scheduler::normalize(m);

        QTemporaryDir dir;
        const QString path = dir.filePath(QStringLiteral("chart.gantt"));
        QCOMPARE(FileFormat::save(path, ChartProject::make(m)), QString());
        const auto loaded = FileFormat::load(path);
        QVERIFY2(loaded.project.has_value(), qPrintable(loaded.error));
        const ChartModel &back = loaded.project->activeChart();
        QCOMPARE(back.items.size(), m.items.size());
        QCOMPARE(back.dependencies.size(), m.dependencies.size());
        for (int i = 0; i < m.dependencies.size(); ++i) {
            Dependency link = back.dependencies[i];
            link.source = {}; // what it was read from, which the original has none of
            QCOMPARE(link, m.dependencies[i]);
        }
        QCOMPARE(back.zoom, 0.5);
        QCOMPARE(back.rowScale, 1.5);
        for (int i = 0; i < m.items.size(); ++i) {
            const GanttItem &a = m.items[i], &b = back.items[i];
            QCOMPARE(b.id, a.id);
            QCOMPARE(b.name, a.name);
            QCOMPARE(b.start, a.start);
            QCOMPARE(b.duration, a.duration);
            QCOMPARE(b.row, a.row);
            QCOMPARE(b.color, a.color);
            QCOMPARE(b.rotation, a.rotation);
            QCOMPARE(b.heightRows, a.heightRows);
            QCOMPARE(b.text.fontFamily, a.text.fontFamily);
            QCOMPARE(b.text.typeface, a.text.typeface);
            QCOMPARE(b.text.pointSize, a.text.pointSize);
            QCOMPARE(b.text.textColor, a.text.textColor);
        }
        QCOMPARE(back.items[2].text.hAlign, std::optional<HAlign>(HAlign::Right));

        // Saving what was loaded changes nothing further.
        QCOMPARE(FileFormat::save(path, *loaded.project), QString());
        const auto again = FileFormat::load(path);
        QVERIFY(again.project);
        QCOMPARE(*again.project, *loaded.project);
    }

    void newerFormatIsRefused()
    {
        QJsonObject root = FileFormat::projectToJson(ChartProject::make(ChartModel::makeNew(kMonday)));
        root[QStringLiteral("formatVersion")] = FileFormat::kCurrentVersion + 1;
        const auto r = FileFormat::projectFromJson(root);
        QVERIFY(!r.project);
        QVERIFY(r.error.contains(QStringLiteral("update Gantlett")));
    }

    void missingKeysDefault()
    {
        // An unstamped (version 0) Mac chart with nothing but its start.
        QJsonObject root;
        root[QStringLiteral("projectStart")] = macInstant(kMonday);
        const auto r = FileFormat::projectFromJson(root);
        QVERIFY2(r.project, qPrintable(r.error));
        QCOMPARE(r.project->sheets.size(), 1);
        QCOMPARE(r.project->sheets[0].name, QStringLiteral("Chart 1"));
        const ChartModel &m = r.project->activeChart();
        QCOMPARE(m.projectStart, kMonday);
        QCOMPARE(m.zoom, 1.0);
        QCOMPARE(m.rowCount, 12);
        QCOMPARE(m.projectEnd, kMonday.addMonths(3));
    }

    void macSampleOpens()
    {
        const auto r = FileFormat::load(sample());
        QVERIFY2(r.project, qPrintable(r.error));
        QCOMPARE(r.project->sheets.size(), 2);
        QCOMPARE(r.project->sheets[0].name, QStringLiteral("Master Schedule"));
        QCOMPARE(r.project->sheets[1].name, QStringLiteral("Executive Summary"));
        const ChartModel &m = r.project->sheets[0].chart;
        QCOMPARE(m.items.size(), 298);
        QCOMPARE(m.dependencies.size(), 219);
        const GanttItem *kickoff = nullptr;
        for (const GanttItem &it : m.items)
            if (it.name == QLatin1String("Programme kickoff"))
                kickoff = &it;
        QVERIFY(kickoff);
        QCOMPARE(kickoff->kind, ItemKind::Milestone);
        QCOMPARE(kickoff->start, m.projectStart);
        QCOMPARE(kickoff->percentComplete, 1.0);
    }

    // Everything the port doesn't model (resources, allocations, baselines, anchoring,
    // timeline flags…) and every value it does survives a read and write untouched.
    void macSampleRoundTripIsLossless()
    {
        const InTimeZone there("Australia/Sydney"); // where it was saved; its days are written as they are here
        const QJsonObject original = readJson(sample());
        const auto r = FileFormat::projectFromJson(original);
        QVERIFY2(r.project, qPrintable(r.error));
        const QJsonObject written = FileFormat::projectToJson(*r.project);
        const QByteArray got = QJsonDocument(written).toJson(QJsonDocument::Indented);
        const QByteArray want = QJsonDocument(original).toJson(QJsonDocument::Indented);
        if (got != want) {
            // Left for diffing: diff /tmp/gantlett-roundtrip-{want,got}.json
            QFile w(QDir::temp().filePath(QStringLiteral("gantlett-roundtrip-want.json")));
            QFile g(QDir::temp().filePath(QStringLiteral("gantlett-roundtrip-got.json")));
            if (w.open(QIODevice::WriteOnly)) w.write(want);
            if (g.open(QIODevice::WriteOnly)) g.write(got);
        }
        QVERIFY2(got == want, "diff /tmp/gantlett-roundtrip-want.json /tmp/gantlett-roundtrip-got.json");
    }

    void movedItemIsRewrittenAndKeepsTheRest()
    {
        auto r = FileFormat::projectFromJson(readJson(sample()));
        QVERIFY(r.project);
        ChartModel &m = r.project->sheets[0].chart;
        GanttItem *allocated = nullptr;
        for (GanttItem &it : m.items)
            if (it.kind == ItemKind::Task && it.source.contains(QStringLiteral("resourceIDs")))
                allocated = &it;
        QVERIFY(allocated);
        const double before = allocated->source[QStringLiteral("startDay")].toDouble();
        allocated->start = allocated->start.addDays(2);
        allocated->name = QStringLiteral("Renamed");
        const QJsonObject chart = FileFormat::chartToJson(m);
        QJsonObject out;
        for (const QJsonValue &v : chart[QStringLiteral("items")].toArray())
            if (v.toObject()[QStringLiteral("id")].toString().compare(allocated->id.toString(QUuid::WithoutBraces), Qt::CaseInsensitive) == 0)
                out = v.toObject();
        QCOMPARE(out[QStringLiteral("startDay")].toDouble(), before + 2);
        QCOMPARE(out[QStringLiteral("name")].toString(), QStringLiteral("Renamed"));
        QCOMPARE(out[QStringLiteral("resourceIDs")], allocated->source[QStringLiteral("resourceIDs")]);
    }

    // Every level of a file keeps keys this build doesn't know (docs/spec/external-ids.md),
    // even once what holds them has been edited.
    void unknownKeysSurviveAtEveryLevel()
    {
        const QString a = QStringLiteral("AAAAAAAA-0000-4000-8000-000000000001");
        const QString b = QStringLiteral("AAAAAAAA-0000-4000-8000-000000000002");
        const QString later = QStringLiteral("fromALaterBuild");
        auto item = [&](const QString &id, int row) {
            return QJsonObject{{QStringLiteral("id"), id}, {QStringLiteral("kind"), QStringLiteral("task")},
                               {QStringLiteral("name"), QStringLiteral("T")}, {QStringLiteral("row"), row},
                               {QStringLiteral("startDay"), row * 5}, {QStringLiteral("durationDays"), 5}, {later, 1}};
        };
        const QJsonObject link{{QStringLiteral("id"), QStringLiteral("AAAAAAAA-0000-4000-8000-000000000003")},
                               {QStringLiteral("fromID"), a}, {QStringLiteral("toID"), b},
                               {QStringLiteral("type"), QStringLiteral("finishToStart")}, {later, 1}};
        const QJsonObject resource{{QStringLiteral("id"), QStringLiteral("AAAAAAAA-0000-4000-8000-000000000004")},
                                   {QStringLiteral("name"), QStringLiteral("Ana")}, {later, 1}};
        const QJsonObject marker{{QStringLiteral("id"), QStringLiteral("AAAAAAAA-0000-4000-8000-000000000005")},
                                 {QStringLiteral("name"), QStringLiteral("Risk")}, {later, 1}};
        const QJsonObject chart{{QStringLiteral("projectStart"), macInstant(kMonday)},
                                {QStringLiteral("projectEnd"), macInstant(kMonday.addMonths(3))},
                                {QStringLiteral("items"), QJsonArray{item(a, 0), item(b, 1)}},
                                {QStringLiteral("dependencies"), QJsonArray{link}},
                                {QStringLiteral("resources"), QJsonArray{resource}},
                                {QStringLiteral("markers"), QJsonArray{marker}}, {later, 1}};
        const QJsonObject connection{{QStringLiteral("id"), QStringLiteral("AAAAAAAA-0000-4000-8000-000000000006")},
                                     {QStringLiteral("kind"), QStringLiteral("somethingNew")}, {later, 1}};
        const QJsonObject root{{QStringLiteral("formatVersion"), 2},
                               {QStringLiteral("sheets"), QJsonArray{QJsonObject{
                                    {QStringLiteral("id"), QStringLiteral("AAAAAAAA-0000-4000-8000-000000000007")},
                                    {QStringLiteral("name"), QStringLiteral("Plan")}, {QStringLiteral("chart"), chart}, {later, 1}}}},
                               {QStringLiteral("connections"), QJsonArray{connection}}, {later, 1}};

        auto r = FileFormat::projectFromJson(root);
        QVERIFY2(r.project, qPrintable(r.error));
        ChartModel &m = r.project->sheets[0].chart;
        m.items[0].name = QStringLiteral("Renamed");
        m.dependencies[0].type = DependencyType::StartToStart;
        m.resources[0].name = QStringLiteral("Ben");
        m.markers[0].name = QStringLiteral("Doubt");
        r.project->sheets[0].name = QStringLiteral("Plan 2");
        r.project->connections[0].name = QStringLiteral("Elsewhere");

        const QJsonObject out = FileFormat::projectToJson(*r.project);
        const QJsonObject sheet = out[QStringLiteral("sheets")][0].toObject();
        const QJsonObject outChart = sheet[QStringLiteral("chart")].toObject();
        QCOMPARE(out[later].toInt(), 1);
        QCOMPARE(sheet[later].toInt(), 1);
        QCOMPARE(outChart[later].toInt(), 1);
        for (const char *list : {"items", "dependencies", "resources", "markers"})
            QVERIFY2(outChart[QLatin1String(list)][0][later].toInt() == 1, list);
        QCOMPARE(out[QStringLiteral("connections")][0][later].toInt(), 1);
        QCOMPARE(out[QStringLiteral("connections")][0][QStringLiteral("kind")].toString(), QStringLiteral("somethingNew"));

        // A copied link and its tasks carry theirs too.
        const QList<QUuid> copies = Ops::pasteSubset(m, Ops::copySubset(m, {m.items[0].id, m.items[1].id}), 0, 5);
        QCOMPARE(copies.size(), 2);
        QCOMPARE(m.items.last().source[later].toInt(), 1);
        QCOMPARE(m.dependencies.last().source[later].toInt(), 1);
    }

    // The settling table, a row at a time.
    void settlingFollowsTheTable()
    {
        using External::Outcome;
        using External::settle;
        const QJsonValue a(QStringLiteral("2027-01-14")), b(QStringLiteral("2027-01-21")), c(QStringLiteral("2027-01-28"));
        const QJsonValue none(QJsonValue::Null), never(QJsonValue::Undefined);
        QCOMPARE(settle(a, a, a), Outcome::Unchanged);
        QCOMPARE(settle(a, b, a), Outcome::Take);
        QCOMPARE(settle(b, a, a), Outcome::Pending);
        QCOMPARE(settle(b, b, a), Outcome::Agree);
        QCOMPARE(settle(b, c, a), Outcome::Clash);
        // Never agreed: the same is agreement, and anything else has to be asked about.
        QCOMPARE(settle(a, a, never), Outcome::Agree);
        QCOMPARE(settle(a, b, never), Outcome::Clash);
        // A guess drawn for a missing date isn't a change until somebody moves it.
        QCOMPARE(settle(a, none, none, a), Outcome::Unchanged);
        QCOMPARE(settle(a, b, none, a), Outcome::Take);
        QCOMPARE(settle(b, none, none, a), Outcome::Pending);
        QCOMPARE(settle(b, c, none, a), Outcome::Clash);
    }

    // A reference is written, read, and removed without touching what's beside it.
    void externalReferencesRoundTrip()
    {
        ChartProject p = ChartProject::make(ChartModel::makeNew(kMonday));
        QVERIFY(!FileFormat::projectToJson(p).contains(QStringLiteral("connections")));
        Connection c;
        c.id = QUuid::createUuid();
        c.kind = QStringLiteral("gitlab");
        c.name = QStringLiteral("gantlett on gitlab.example.com");
        c.server = QStringLiteral("https://gitlab.example.com");
        c.project = QStringLiteral("7");
        c.options = QJsonObject{{QStringLiteral("groupBy"), QStringLiteral("milestone")}};
        c.lastRefreshed = QDateTime(QDate(2026, 12, 25), QTime(9, 0), QTimeZone::UTC);
        p.connections = {c};
        GanttItem t = GanttItem::make(ItemKind::Task, kMonday, 0);
        ExternalRef ref;
        ref.connection = c.id;
        ref.kind = QStringLiteral("issue");
        ref.id = QStringLiteral("4211");
        ref.key = QStringLiteral("#42");
        ref.synced = QJsonObject{{QStringLiteral("due"), QStringLiteral("2027-01-14")}};
        t.external = ref;
        p.activeChart().items = {t};
        const QUuid ana = p.activeChart().addResource(QStringLiteral("Ana"));
        ExternalRef user = ref;
        user.kind = QStringLiteral("user");
        p.activeChart().findResource(ana)->external = user;

        auto r = FileFormat::projectFromJson(FileFormat::projectToJson(p));
        QVERIFY(r.project);
        ChartModel &m = r.project->activeChart();
        QVERIFY(m.items[0].external && m.items[0].external->matches(ref));
        QCOMPARE(m.items[0].external->synced, ref.synced);
        QCOMPARE(m.items[0].external->key, ref.key);
        QVERIFY(m.resources[0].external && m.resources[0].external->matches(user));
        QCOMPARE(r.project->connections.size(), 1);
        QCOMPARE(r.project->connections[0].server, c.server);
        QCOMPARE(r.project->connections[0].options, c.options);
        QCOMPARE(r.project->connections[0].lastRefreshed, c.lastRefreshed);

        // Only what's set is written.
        const QJsonObject bare = FileFormat::projectToJson(p)[QStringLiteral("connections")][0].toObject();
        QVERIFY(!bare.contains(QStringLiteral("projectPath")));
        QVERIFY(!m.items[0].external->toJson().contains(QStringLiteral("part")));
        QCOMPARE(FileFormat::projectToJson(*r.project)[QStringLiteral("connections")][0].toObject(), bare);

        // Disconnected, it's gone from the file too.
        m.items[0].external.reset();
        const QJsonObject chart = FileFormat::chartToJson(m);
        QVERIFY(!chart[QStringLiteral("items")][0].toObject().contains(QStringLiteral("external")));

        // One this build can't make sense of is left alone.
        GanttItem odd = m.items[0];
        odd.source[QStringLiteral("external")] = QStringLiteral("something else");
        m.items = {odd};
        QCOMPARE(FileFormat::chartToJson(m)[QStringLiteral("items")][0][QStringLiteral("external")].toString(),
                 QStringLiteral("something else"));
    }

    // One thing elsewhere, one object here.
    void copiesStandForNothingElsewhere()
    {
        ChartProject p = ChartProject::make(ChartModel::makeNew(kMonday));
        Connection c;
        c.id = QUuid::createUuid();
        c.kind = QStringLiteral("gitlab");
        p.connections = {c};
        ExternalRef ref;
        ref.connection = c.id;
        ref.kind = QStringLiteral("issue");
        ref.id = QStringLiteral("4211");
        GanttItem t = GanttItem::make(ItemKind::Task, kMonday, 0);
        t.external = ref;
        p.activeChart().items = {t};
        // As opened from a file, so that a reference left behind in the source would show.
        p = *FileFormat::projectFromJson(FileFormat::projectToJson(p)).project;
        ChartModel &m = p.activeChart();
        const QJsonObject payload = Ops::copySubset(m, {t.id});

        // A copy.
        ChartModel copied = m;
        Ops::pasteSubset(copied, payload, 1, 1);
        QVERIFY(copied.items[0].external);
        QVERIFY(!copied.items[1].external);
        QVERIFY(!FileFormat::chartToJson(copied)[QStringLiteral("items")][1].toObject().contains(QStringLiteral("external")));

        // A cut: kept while nothing else holds it and the project knows the connection.
        auto keeps = [&](const ExternalRef &r) { return External::canKeep(p, r); };
        QVERIFY(!External::canKeep(p, ref)); // the original is still there
        ChartModel cut = m;
        cut.items.clear();
        m.items.clear();
        Ops::pasteSubset(cut, payload, 0, 0, keeps);
        QVERIFY(cut.items[0].external && cut.items[0].external->matches(ref));
        QVERIFY(!External::canKeep(ChartProject::make(), ref)); // another project
        m = cut;
        Ops::pasteSubset(cut, payload, 0, 1, keeps); // pasted a second time
        QVERIFY(!cut.items[1].external);

        // A duplicated tab's objects are new; its resources are one to a chart, and stay.
        const QUuid ana = m.addResource(QStringLiteral("Ana"));
        m.findResource(ana)->external = ref;
        p.duplicateSheet(p.activeSheetID);
        QVERIFY(!p.activeChart().items[0].external);
        QVERIFY(p.activeChart().resources[0].external);
        QVERIFY(p.sheets[0].chart.items[0].external);
        QVERIFY(External::duplicates(p).isEmpty());

        // A file that breaks the rule: the later one counts as unconnected.
        p.activeChart().items[0].external = ref;
        const auto broken = External::duplicates(p);
        QCOMPARE(broken.size(), 1);
        QCOMPARE(broken[0].sheet, p.activeSheetID);
        QCOMPARE(broken[0].owner, p.activeChart().items[0].id);
    }

    // GitLab (docs/spec/gitlab.md), against its own JSON: samples/gitlab/issues.json.
    // What a push would offer: what the chart changed, and nothing it made up.
    void gitlabKnowsWhatsWaiting()
    {
        ChartProject p = gitlabProject();
        QJsonArray issues = gitlabIssues();
        const QUuid c = p.connections[0].id, sheet = p.activeSheetID;
        auto refresh = [&] { return GitLab::refresh(p, c, GitLab::Fetched::fromJson(issues), kGitLabToday); };
        refresh();
        auto item = [&](const char *name) -> GanttItem & {
            for (GanttItem &it : p.activeChart().items)
                if (it.name == QLatin1String(name))
                    return it;
            qFatal("no item called %s", name);
        };
        auto waiting = [&](const QUuid &id) {
            QStringList out;
            for (const GitLab::Change &w : GitLab::pending(p, sheet, id))
                out << QStringLiteral("%1: %2 > %3").arg(GitLab::fieldName(w.field), GitLab::valueText(p, sheet, w.field, w.agreed),
                                                          GitLab::valueText(p, sheet, w.field, w.chart));
            return out;
        };
        for (const GanttItem &it : p.activeChart().items)
            QVERIFY2(waiting(it.id).isEmpty(), qPrintable(it.name));

        GanttItem &design = item("Design the importer");
        const QUuid id = design.id;
        design.name = QStringLiteral("Design the reader");
        design.duration += 3;
        design.percentComplete = 1;
        QCOMPARE(waiting(id), (QStringList{QStringLiteral("Name: Design the importer > Design the reader"),
                                           QStringLiteral("Due date: 8 Jan 2027 > 11 Jan 2027"), QStringLiteral("State: Open > Closed")}));
        item("Beta due").start = QDate(2027, 2, 1);
        QCOMPARE(waiting(item("Beta due").id), QStringList{QStringLiteral("Due date: 29 Jan 2027 > 1 Feb 2027")});
        // A second object for the same issue counts as unconnected.
        GanttItem copy = item("Shipped");
        copy.id = QUuid::createUuid();
        copy.name = QStringLiteral("Copy");
        p.activeChart().items.push_back(copy);
        QVERIFY(waiting(copy.id).isEmpty());
        p.activeChart().items.removeLast();

        // Taken out of its milestone is a change; a milestone that isn't there to be in is not.
        GanttItem &shipped = item("Shipped");
        const QUuid beta = shipped.parent;
        shipped.parent = QUuid();
        QCOMPARE(waiting(shipped.id), QStringList{QStringLiteral("Milestone: Beta > None")});
        const ChartProject before = p;
        p.activeChart().find(beta)->external.reset();
        External::settleDismissed(p, before);
        QVERIFY(waiting(item("Shipped").id).isEmpty());
        QVERIFY(waiting(item("Due only").id).isEmpty());
        // Nor does it stop GitLab moving the issue to one that is.
        for (int i = 0; i < issues.size(); ++i)
            if (issues[i][QStringLiteral("title")].toString() == QLatin1String("Due only")) {
                QJsonObject o = issues[i].toObject();
                o[QStringLiteral("milestone")] = QJsonObject{{QStringLiteral("id"), 72}, {QStringLiteral("title"), QStringLiteral("Later")}};
                issues[i] = o;
            }
        QVERIFY(refresh().clashes.isEmpty());
        QCOMPARE(item("Due only").parent, item("Later").id);

        // Everything disconnected: the plan stays, standing for nothing.
        const int count = p.activeChart().items.size();
        External::removeConnection(p, c);
        QVERIFY(p.connections.isEmpty());
        QCOMPARE(p.activeChart().items.size(), count);
        for (const GanttItem &it : p.activeChart().items)
            QVERIFY(!it.external);
        for (const Resource &r : p.activeChart().resources)
            QVERIFY(!r.external);
    }
    // What this server can't take is said once, and not offered.
    void gitlabReviewKnowsTheServer()
    {
        const GitLab::Limits community = GitLab::Limits::from(QStringLiteral("19.5.11"), false, {});
        QVERIFY(community.setsStart && !community.severalAssignees);
        QVERIFY(!GitLab::Limits::from(QStringLiteral("18.11.0-ee"), true, {}).setsStart);
        QVERIFY(GitLab::Limits::from(QStringLiteral("20.0.0-pre"), true, QStringLiteral("premium")).setsStart);
        QVERIFY(GitLab::Limits::from(QStringLiteral("19.6.0-ee"), true, {}).severalAssignees);
        QVERIFY(!GitLab::Limits::from(QStringLiteral("19.6.0-ee"), true, QStringLiteral("free")).severalAssignees);

        ChartProject p = gitlabProject();
        const QUuid c = p.connections[0].id;
        GitLab::refresh(p, c, GitLab::Fetched::fromJson(gitlabIssues()), kGitLabToday);
        ChartModel &m = p.activeChart();
        auto item = [&](const char *name) -> GanttItem & {
            for (GanttItem &it : m.items)
                if (it.name == QLatin1String(name))
                    return it;
            qFatal("no item called %s", name);
        };
        QVERIFY(GitLab::review(p, c, community).offers.isEmpty());

        // Shipped has Ana and Ben: with one of them changed, the first goes.
        const QUuid cam = m.addResource(QStringLiteral("Cam Lee"));
        m.findResource(cam)->external = ExternalRef{};
        m.findResource(cam)->external->connection = c;
        m.findResource(cam)->external->kind = QStringLiteral("user");
        m.findResource(cam)->external->id = QStringLiteral("99");
        GanttItem &design = item("Design the importer");
        design.resourceIDs = {cam, m.resources[0].id};
        design.start = design.start.addDays(1);
        auto review = GitLab::review(p, c, community);
        QStringList fields;
        for (const GitLab::Offer &o : review.offers)
            fields << o.field;
        QCOMPARE(fields, (QStringList{QStringLiteral("start"), QStringLiteral("due"), QStringLiteral("assignees")}));
        QCOMPARE(review.offers[2].value, QJsonValue(QJsonArray{QStringLiteral("99")}));
        QCOMPARE(review.notes.size(), 1);
        QVERIFY2(review.notes[0].contains(QLatin1String("one assignee")) && review.notes[0].contains(m.resources[0].name), qPrintable(review.notes[0]));
        const auto old = GitLab::review(p, c, {false, true});
        QCOMPARE(old.offers.size(), 2);
        QVERIFY(old.notes[0].contains(QLatin1String("too old")));

        // Sent, the one GitLab couldn't hold isn't offered again, and refreshing leaves both.
        const GitLab::Step step = GitLab::step(review.offers, {{QStringLiteral("start"), review.offers[0].agreed},
                                                              {QStringLiteral("due"), review.offers[1].value},
                                                              {QStringLiteral("assignees"), review.offers[2].agreed}});
        QCOMPARE(step.already.size(), 1);
        QCOMPARE(step.body.keys(), (QStringList{QStringLiteral("assignee_ids"), QStringLiteral("start_date")}));
        QCOMPARE(step.body[QStringLiteral("assignee_ids")].toArray(), QJsonArray{99});
        for (const GitLab::Offer &o : std::as_const(review.offers))
            GitLab::recordPushed(p, o, o.value);
        QVERIFY(GitLab::review(p, c, community).offers.isEmpty());

        // Clearing is a value too.
        GitLab::Offer none = review.offers[2];
        none.value = QJsonArray();
        QCOMPARE(GitLab::step({none}, {{QStringLiteral("assignees"), none.agreed}}).body[QStringLiteral("assignee_ids")], QJsonValue(QJsonArray()));
        none.field = QStringLiteral("milestone");
        none.agreed = QStringLiteral("71");
        none.value = QJsonValue(QJsonValue::Null);
        QCOMPARE(GitLab::step({none}, {{QStringLiteral("milestone"), none.agreed}}).body[QStringLiteral("milestone_id")], QJsonValue(0));

        // A group's milestone, and an issue that's gone, aren't offered.
        GanttItem &due = item("Beta due");
        due.start = due.start.addDays(3);
        QCOMPARE(GitLab::review(p, c, community).offers.size(), 1);
        due.external->url = QStringLiteral("https://gitlab.example.com/groups/tools/-/milestones/1");
        item("Shipped").name = QStringLiteral("Gone");
        item("Gone").external->notFound = true;
        review = GitLab::review(p, c, community);
        QVERIFY(review.offers.isEmpty());
        QCOMPARE(review.notes.size(), 2);
    }
    // Tasks with no issue, where the connection's are: what one would be made with.
    void gitlabDraftsNewIssues()
    {
        const GitLab::Limits community{true, false};
        ChartProject p = gitlabProject();
        const QUuid c = p.connections[0].id;
        GitLab::refresh(p, c, GitLab::Fetched::fromJson(gitlabIssues()), kGitLabToday);
        ChartModel &m = p.activeChart();
        auto find = [&](const char *name) { return std::find_if(m.items.begin(), m.items.end(), [&](const GanttItem &it) { return it.name == QLatin1String(name); }); };
        const QUuid beta = find("Beta")->id;
        const QVector<QUuid> team = find("Shipped")->resourceIDs;
        QVERIFY(team.size() == 2);
        auto add = [&](const char *name, const QUuid &parent, ItemKind kind = ItemKind::Task) {
            GanttItem it = GanttItem::make(kind, QDate(2027, 1, 11), 40 + int(m.items.size()));
            it.name = QString::fromLatin1(name);
            it.parent = parent;
            it.duration = 5;
            m.items.push_back(it);
            return it.id;
        };
        const QUuid inside = add(" Inside ", beta);
        add("Outside", {});
        add("A milestone", beta, ItemKind::Milestone);
        add("  ", beta);
        // Outside a milestone's summary, only on the connection's own tab.
        auto drafts = GitLab::review(p, c, community).drafts;
        QCOMPARE(drafts.size(), 1);
        QCOMPARE(drafts[0].name, QStringLiteral("Inside"));
        p.connections[0].options[QStringLiteral("tab")] = p.activeSheetID.toString(QUuid::WithoutBraces);
        QCOMPARE(GitLab::review(p, c, community).drafts.size(), 2);

        m.find(inside)->resourceIDs = team;
        m.find(inside)->notes = QStringLiteral("See /usr\n/close\n  /assign @ana\n/ not one");
        const GitLab::Draft draft = GitLab::review(p, c, community).drafts[0];
        const QJsonObject body = draft.body();
        QCOMPARE(body.keys(), (QStringList{QStringLiteral("assignee_ids"), QStringLiteral("description"), QStringLiteral("due_date"),
                                           QStringLiteral("milestone_id"), QStringLiteral("start_date"), QStringLiteral("title")}));
        QCOMPARE(body[QStringLiteral("title")].toString(), QStringLiteral("Inside"));
        QCOMPARE(body[QStringLiteral("start_date")].toString(), QStringLiteral("2027-01-11"));
        QCOMPARE(body[QStringLiteral("due_date")].toString(), QStringLiteral("2027-01-15"));
        QCOMPARE(body[QStringLiteral("milestone_id")].toInt(), 71);
        QCOMPARE(body[QStringLiteral("assignee_ids")].toArray().size(), 1);
        // A line GitLab would carry out is escaped, and nothing else is.
        QCOMPARE(body[QStringLiteral("description")].toString(), QStringLiteral("See /usr\n\\/close\n  \\/assign @ana\n/ not one"));
        QCOMPARE(GitLab::draftText(p, draft), QStringLiteral("11 Jan 2027 to 15 Jan 2027, %1, Beta").arg(m.findResource(team[0])->name));

        // Made, it stands for the issue, and what GitLab couldn't hold isn't offered.
        QJsonObject made{{QStringLiteral("id"), 5000}, {QStringLiteral("iid"), 50}, {QStringLiteral("title"), QStringLiteral("Inside")},
                         {QStringLiteral("state"), QStringLiteral("opened")}, {QStringLiteral("start_date"), QStringLiteral("2027-01-11")},
                         {QStringLiteral("due_date"), QStringLiteral("2027-01-15")},
                         {QStringLiteral("assignees"), QJsonArray{QJsonObject{{QStringLiteral("id"), body[QStringLiteral("assignee_ids")][0]}}}},
                         {QStringLiteral("milestone"), QJsonObject{{QStringLiteral("id"), 71}, {QStringLiteral("title"), QStringLiteral("Beta")}}}};
        m.find(inside)->name = QStringLiteral("Inside");
        const GitLab::Issue issue = *GitLab::Issue::fromJson(made);
        QVERIFY(!GitLab::isKnown(p, c, issue));
        GitLab::recordCreated(p, c, draft, issue);
        QVERIFY(GitLab::isKnown(p, c, issue));
        QCOMPARE(m.find(inside)->external->key, QStringLiteral("#50"));
        QVERIFY(GitLab::pending(p, p.activeSheetID, inside).isEmpty());
        QCOMPARE(GitLab::review(p, c, community).drafts.size(), 1);
        // Too old a server for starts makes it without, and that isn't offered either.
        const GitLab::Draft old = GitLab::review(p, c, {false, false}).drafts[0];
        QVERIFY(!old.body().contains(QStringLiteral("start_date")));
        // An issue with a reference already isn't given another.
        GitLab::recordCreated(p, c, old, issue);
        QCOMPARE(GitLab::review(p, c, community).drafts.size(), 1);
    }
    // Where GitLab has what a clash or a change is about.
    void gitlabOutlinesWhereItHasThings()
    {
        ChartProject p = gitlabProject();
        const QUuid c = p.connections[0].id, sheet = p.activeSheetID;
        GitLab::refresh(p, c, GitLab::Fetched::fromJson(gitlabIssues()), kGitLabToday);
        ChartModel &m = p.activeChart();
        GanttItem &task = *std::find_if(m.items.begin(), m.items.end(), [](const GanttItem &it) {
            return it.kind == ItemKind::Task && it.external && it.external->synced[QStringLiteral("start")].isString()
                && it.external->synced[QStringLiteral("due")].isString();
        });
        const QDate start = task.start, finish = task.finish();
        const QString kStart = QStringLiteral("start"), kDue = QStringLiteral("due");
        auto text = [](const QDate &d) { return d.toString(Qt::ISODate); };
        auto clash = [&](const QString &field, const QJsonValue &theirs) { return GitLab::Clash{sheet, task.id, field, {}, theirs}; };
        auto one = [&](const QVector<GitLab::Clash> &clashes) { return GitLab::outlines(p, clashes).value(0); };

        // One date clashing: the other is the one agreed.
        QCOMPARE(one({clash(kDue, text(finish.addDays(4)))}), (GitLab::Outline{sheet, task.id, start, finish.addDays(5), false}));
        QCOMPARE(one({clash(kStart, text(start.addDays(-3))), clash(kDue, text(start))}),
                 (GitLab::Outline{sheet, task.id, start.addDays(-3), start.addDays(1), false}));
        // One it has none of leaves the bar's length; with neither, or no date at issue, nothing.
        const int length = int(task.duration);
        QCOMPARE(one({clash(kStart, QJsonValue()), clash(kDue, text(finish.addDays(6)))}),
                 (GitLab::Outline{sheet, task.id, finish.addDays(7 - length), finish.addDays(7), false}));
        QVERIFY(GitLab::outlines(p, {clash(kStart, QJsonValue()), clash(kDue, QJsonValue())}).isEmpty());
        QVERIFY(GitLab::outlines(p, {clash(QStringLiteral("title"), QStringLiteral("Theirs"))}).isEmpty());
        // Back to front, it's still somewhere.
        QCOMPARE(one({clash(kStart, text(start.addDays(9))), clash(kDue, text(start.addDays(2)))}),
                 (GitLab::Outline{sheet, task.id, start.addDays(2), start.addDays(10), false}));

        // A change waiting to be sent: where GitLab has it now, though only one date is ticked.
        task.start = start.addDays(14);
        auto offers = GitLab::review(p, c, {true, false}).offers;
        offers.removeIf([&](const GitLab::Offer &o) { return o.field != kDue; });
        QCOMPARE(offers.size(), 1);
        const auto moved = GitLab::outlines(p, offers);
        QCOMPARE(moved.size(), 1);
        QCOMPARE(moved[0], (GitLab::Outline{sheet, task.id, start, finish, true}));
        // Put back, there's nothing to show.
        task.start = start;
        QVERIFY(GitLab::outlines(p, offers).isEmpty());

        // A milestone is on its day.
        const GanttItem *mark = nullptr;
        for (const GanttItem &it : std::as_const(m.items))
            if (it.kind == ItemKind::Milestone && it.external)
                mark = &it;
        QVERIFY(mark);
        const QDate there = mark->start.addDays(5);
        QCOMPARE(one({{sheet, mark->id, kDue, {}, text(there)}}), (GitLab::Outline{sheet, mark->id, there, there, false}));
    }
    // GitLab's tasks go in the issue that holds them, which becomes a summary.
    void gitlabNestsTasks()
    {
        const GitLab::Limits community{true, false};
        ChartProject p = gitlabProject();
        const QUuid c = p.connections[0].id, sheet = p.activeSheetID;
        GitLab::Fetched fetched = gitlabNested();
        auto refresh = [&] { return GitLab::refresh(p, c, fetched, kGitLabToday); };
        auto item = [&](const char *name) -> GanttItem & {
            for (GanttItem &it : p.activeChart().items)
                if (it.name == QLatin1String(name))
                    return it;
            qFatal("no item called %s", name);
        };
        auto parent = [&](const char *name) {
            const GanttItem *up = p.activeChart().find(item(name).parent);
            return up ? up->name : QString();
        };
        auto issue = [&](const char *title) -> GitLab::Issue & {
            return *std::find_if(fetched.issues.begin(), fetched.issues.end(), [&](const GitLab::Issue &i) { return i.title == QLatin1String(title); });
        };
        auto fields = [&](const char *name) {
            QStringList out;
            for (const GitLab::Change &w : GitLab::pending(p, sheet, item(name).id))
                out << w.field;
            return out;
        };
        const QString design = QStringLiteral("Design the importer"), beta = QStringLiteral("Beta");

        QCOMPARE(refresh().added.size(), 11);
        QCOMPARE(item("Design the importer").kind, ItemKind::Summary);
        QCOMPARE(parent("Design the importer"), beta);
        QCOMPARE(parent("Draw it"), design);
        QCOMPARE(parent("Write it"), design);
        QCOMPARE(item("Draw it").row, item("Design the importer").row + 1);
        QCOMPARE(item("Write it").row, item("Design the importer").row + 2);
        QCOMPARE(item("Design the importer").finish(), QDate(2027, 1, 13)); // its tasks', not its own
        QCOMPARE(parent("In nothing"), QString());
        QCOMPARE(parent("In one not here"), beta);
        QSet<int> rows;
        for (const GanttItem &it : p.activeChart().items)
            rows.insert(it.row);
        QCOMPARE(rows.size(), p.activeChart().items.size()); // each its own
        // None of which is a change to send, or found again by the next refresh.
        QVERIFY(GitLab::review(p, c, community).isEmpty());
        const ChartProject settled = p;
        QVERIFY(refresh().updated.isEmpty());
        QVERIFY(p == settled);

        // Taken out in GitLab, it goes to its own milestone, or to none.
        issue("Draw it").parent = QString();
        QCOMPARE(refresh().updated, QVector<QUuid>{item("Draw it").id});
        QCOMPARE(parent("Draw it"), QString());
        QCOMPARE(item("Design the importer").kind, ItemKind::Summary);
        // Moved between issues; and the one left with nothing is a task again, with its dates.
        issue("Write it").parent = QStringLiteral("4203");
        refresh();
        QCOMPARE(parent("Write it"), QStringLiteral("Due only"));
        QCOMPARE(item("Due only").kind, ItemKind::Summary);
        QCOMPARE(item("Design the importer").kind, ItemKind::Task);
        QCOMPARE(item("Design the importer").start, QDate(2027, 1, 4));
        QCOMPARE(item("Design the importer").finish(), QDate(2027, 1, 9));
        QVERIFY(GitLab::review(p, c, community).isEmpty());

        // An issue moved to another milestone takes its tasks with it, a row each.
        GitLab::Issue &due = issue("Due only");
        due.milestone = issue("Someday").milestone;
        refresh();
        QCOMPARE(parent("Due only"), QStringLiteral("Later"));
        QCOMPARE(parent("Write it"), QStringLiteral("Due only"));
        QCOMPARE(item("Write it").row, item("Due only").row + 1);

        // Moved on the chart, that's the change to send; its milestone goes unsaid.
        item("Write it").parent = item("Due only").parent;
        QCOMPARE(fields("Write it"), (QStringList{QStringLiteral("milestone"), QStringLiteral("parent")}));
        p.activeChart().find(item("Design the importer").id)->kind = ItemKind::Summary;
        item("Write it").parent = item("Design the importer").id;
        QCOMPARE(fields("Write it"), QStringList{QStringLiteral("parent")});
        const auto offers = GitLab::review(p, c, community).offers;
        QCOMPARE(offers.size(), 1);
        QCOMPARE(GitLab::valueText(p, sheet, offers[0].field, offers[0].agreed), QStringLiteral("#3 Due only"));
        QCOMPARE(GitLab::valueText(p, sheet, offers[0].field, offers[0].value), QStringLiteral("#1 Design the importer"));
        // Both moved it: a clash, settled either way.
        issue("Write it").parent = QStringLiteral("4204");
        const auto clashes = refresh().clashes;
        QCOMPARE(clashes.size(), 1);
        QCOMPARE(clashes[0].field, QStringLiteral("parent"));
        ChartProject mine = p;
        GitLab::resolve(mine, clashes[0], false, fetched);
        QVERIFY(GitLab::refresh(mine, c, fetched, kGitLabToday).clashes.isEmpty());
        QCOMPARE(GitLab::review(mine, c, community).offers.size(), 1);
        GitLab::resolve(p, clashes[0], true, fetched);
        QCOMPARE(parent("Write it"), QStringLiteral("Start only"));
        QCOMPARE(item("Design the importer").kind, ItemKind::Task);
        QVERIFY(refresh().updated.isEmpty());

        // An issue in an issue is the chart's own doing.
        item("Someday").parent = item("Start only").id;
        QVERIFY(!fields("Someday").contains(QStringLiteral("parent")));
        // One whose issue only now arrives goes in it.
        GitLab::Issue late = issue("No dates at all");
        late.id = QStringLiteral("9999");
        late.key = QStringLiteral("#99");
        late.title = QStringLiteral("Late");
        fetched.issues << late;
        refresh();
        QCOMPARE(parent("In one not here"), QStringLiteral("Late"));
    }

    // What it does for a chart from before nesting, or with a link in the way, or none wanted.
    void gitlabNestingKeepsItsDistance()
    {
        ChartProject p = gitlabProject();
        const QUuid c = p.connections[0].id;
        const GitLab::Fetched nested = gitlabNested();
        GitLab::Fetched flat = nested;
        for (GitLab::Issue &i : flat.issues) {
            i.isTask = false;
            i.parent.reset();
        }
        GitLab::refresh(p, c, flat, kGitLabToday);
        auto find = [](ChartProject &q, const char *name) {
            for (GanttItem &it : q.activeChart().items)
                if (it.name == QLatin1String(name))
                    return &it;
            return static_cast<GanttItem *>(nullptr);
        };
        QCOMPARE(find(p, "Design the importer")->kind, ItemKind::Task);
        // An older chart's are nested by its next refresh, with no clash.
        ChartProject older = p;
        const auto result = GitLab::refresh(older, c, nested, kGitLabToday);
        QVERIFY(result.clashes.isEmpty());
        QCOMPARE(find(older, "Draw it")->parent, find(older, "Design the importer")->id);

        // A link between the two would tie the summary to its own contents.
        ChartProject linked = p;
        Dependency d;
        d.id = QUuid::createUuid();
        d.from = find(linked, "Design the importer")->id;
        d.to = find(linked, "Draw it")->id;
        linked.activeChart().dependencies.push_back(d);
        GitLab::refresh(linked, c, nested, kGitLabToday);
        QVERIFY(find(linked, "Draw it")->parent.isNull());
        QCOMPARE(find(linked, "Write it")->parent, find(linked, "Design the importer")->id);
        for (const GitLab::Offer &o : GitLab::review(linked, c, {true, false}).offers)
            QVERIFY(o.field != QLatin1String("parent"));

        // Grouped by nothing, it stays a flat list.
        p.connections[0].options[QStringLiteral("groupBy")] = QStringLiteral("nothing");
        GitLab::refresh(p, c, nested, kGitLabToday);
        QCOMPARE(find(p, "Design the importer")->kind, ItemKind::Task);
        QVERIFY(find(p, "Draw it")->parent.isNull());

        // A task drawn in an issue is made as one of its tasks.
        ChartProject q = older;
        GanttItem fresh = GanttItem::make(ItemKind::Task, QDate(2027, 1, 13), 60);
        fresh.name = QStringLiteral("Test it");
        fresh.duration = 2;
        fresh.parent = find(q, "Design the importer")->id;
        q.activeChart().items.push_back(fresh);
        const auto drafts = GitLab::review(q, c, {true, false}).drafts;
        QCOMPARE(drafts.size(), 1);
        QCOMPARE(drafts[0].body()[QStringLiteral("issue_type")].toString(), QStringLiteral("task"));
        QVERIFY(!drafts[0].body().contains(QStringLiteral("milestone_id")));
        QVERIFY(GitLab::draftText(q, drafts[0]).endsWith(QLatin1String("in #1 Design the importer")));
    }

    // A file can hold any address: only one on the connection's own server is opened.
    void externalPagesStayOnTheirServer()
    {
        const ChartProject p = gitlabProject();
        ExternalRef ref;
        ref.connection = p.connections[0].id;
        auto opens = [&](const char *url) {
            ref.url = QString::fromLatin1(url);
            return External::page(p, ref).isValid();
        };
        QVERIFY(opens("https://gitlab.example.com/tools/planner/-/issues/1"));
        QVERIFY(opens("https://gitlab.example.com:443/tools/planner/-/issues/1"));
        for (const char *url : {"http://gitlab.example.com/a", "https://gitlab.example.com:8443/a", "https://gitlab.example.com.evil.com/a",
                                "https://gitlab.example.com@evil.com/a", "https://evil.com/gitlab.example.com", "file:///etc/passwd", "javascript:alert(1)", ""})
            QVERIFY2(!opens(url), url);
        ref.connection = QUuid::createUuid();
        QVERIFY(!opens("https://gitlab.example.com/a"));
    }
    void gitlabConnectsOnATabOfItsOwn()
    {
        const auto fetched = GitLab::Fetched::fromJson(gitlabIssues());
        ChartProject empty = gitlabProject();
        const Connection c = empty.connections.takeFirst();
        ChartProject p = empty;
        auto r = GitLab::connect(p, c, QStringLiteral("Planner"), fetched, {}, kGitLabToday);
        QCOMPARE(r.added.size(), 7);
        QCOMPARE(p.sheets.size(), 2);
        QVERIFY(p.sheets[0].chart.items.isEmpty());
        QCOMPARE(p.activeSheet().name, QStringLiteral("Planner"));
        QCOMPARE(GitLab::issueNumbers(p, c.id).value(QStringLiteral("4201")), QStringLiteral("1"));
        QVERIFY(GitLab::isInUse(p, c.id));

        // Its tab deleted, connecting to the same place again starts afresh, not twice over.
        p.removeSheet(p.activeSheetID);
        QVERIFY(!GitLab::isInUse(p, c.id));
        Connection second = c;
        second.id = QUuid::createUuid();
        r = GitLab::connect(p, second, QStringLiteral("Planner"), fetched, {}, kGitLabToday);
        QCOMPARE(r.added.size(), 7);
        QCOMPARE(p.connections.size(), 1);

        // Everything matched is on one tab: that's its tab, and no other is made.
        ChartProject drawn = empty;
        GanttItem t = GanttItem::make(ItemKind::Task, QDate(2027, 1, 4), 0);
        t.name = QStringLiteral("Design the importer");
        drawn.activeChart().items = {t};
        ChartProject trial = drawn;
        trial.connections = {c};
        const auto matches = GitLab::nameMatches(trial, c.id, fetched);
        QCOMPARE(matches.size(), 1);
        r = GitLab::connect(drawn, c, QStringLiteral("Planner"), fetched, matches, kGitLabToday);
        QCOMPARE(drawn.sheets.size(), 1);
        QCOMPARE(r.added.size(), 6);
        QCOMPARE(drawn.activeChart().find(t.id)->external->key, QStringLiteral("#1"));
    }
    // Taking GitLab's side brings somebody the chart hasn't met by name.
    void gitlabClashesNamePeople()
    {
        ChartProject p = gitlabProject();
        QJsonArray issues = gitlabIssues();
        const QUuid c = p.connections[0].id;
        GitLab::refresh(p, c, GitLab::Fetched::fromJson(issues), kGitLabToday);
        for (GanttItem &it : p.activeChart().items)
            if (it.name == QLatin1String("Shipped"))
                it.resourceIDs.clear();
        QJsonObject o = issues[2].toObject();
        for (int i = 0; i < issues.size(); ++i)
            if (issues[i][QStringLiteral("title")].toString() == QLatin1String("Shipped")) {
                o = issues[i].toObject();
                o[QStringLiteral("assignees")] = QJsonArray{QJsonObject{{QStringLiteral("id"), 99}, {QStringLiteral("name"), QStringLiteral("Cam Lee")}}};
                issues[i] = o;
            }
        const auto fetched = GitLab::Fetched::fromJson(issues);
        const auto r = GitLab::refresh(p, c, fetched, kGitLabToday);
        QCOMPARE(r.clashes.size(), 1);
        QCOMPARE(GitLab::fieldName(r.clashes[0].field), QStringLiteral("Assignees"));
        QCOMPARE(GitLab::valueText(p, r.clashes[0].sheet, r.clashes[0].field, r.clashes[0].chart, fetched), QStringLiteral("None"));
        QCOMPARE(GitLab::valueText(p, r.clashes[0].sheet, r.clashes[0].field, r.clashes[0].gitlab, fetched), QStringLiteral("Cam Lee"));
        GitLab::resolve(p, r.clashes[0], true, fetched);
        QCOMPARE(p.activeChart().resources.last().name, QStringLiteral("Cam Lee"));
    }
    void gitlabIssuesBecomeAPlan()
    {
        ChartProject p = gitlabProject();
        const auto r = GitLab::refresh(p, p.connections[0].id, GitLab::Fetched::fromJson(gitlabIssues()), kGitLabToday);
        const ChartModel &m = p.activeChart();
        QCOMPARE(r.added.size(), 7);
        QCOMPARE(r.clashes.size(), 0);

        // By milestone, the undated last, then what's in none; by start within each.
        QVector<const GanttItem *> byRow;
        for (const GanttItem &it : m.items)
            byRow.push_back(&it);
        std::sort(byRow.begin(), byRow.end(), [](auto *a, auto *b) { return a->row < b->row; });
        QStringList names;
        for (const GanttItem *it : byRow)
            names << it->name;
        QCOMPARE(names, (QStringList{QStringLiteral("Beta"), QStringLiteral("Design the importer"), QStringLiteral("Shipped"),
                                     QStringLiteral("Due only"), QStringLiteral("Start only"), QStringLiteral("Back to front"),
                                     QStringLiteral("Beta due"), QStringLiteral("Later"), QStringLiteral("Someday"),
                                     QStringLiteral("No dates at all")}));
        for (int i = 0; i < byRow.size(); ++i)
            QCOMPARE(byRow[i]->row, i);

        auto span = [&](const char *name) {
            const GanttItem &it = named(m, QString::fromLatin1(name));
            return std::pair(it.start, it.finish().addDays(-1));
        };
        // GitLab's due date is the last day of work.
        QCOMPARE(span("Design the importer"), std::pair(QDate(2027, 1, 4), QDate(2027, 1, 8)));
        QCOMPARE(span("Shipped"), std::pair(QDate(2027, 1, 5), QDate(2027, 1, 5)));
        QCOMPARE(span("Due only"), std::pair(QDate(2027, 1, 11), QDate(2027, 1, 15)));
        QCOMPARE(span("Start only"), std::pair(QDate(2027, 1, 14), QDate(2027, 1, 20)));
        QCOMPARE(span("Back to front"), std::pair(QDate(2027, 1, 13), QDate(2027, 1, 13)));
        QCOMPARE(r.backToFront, QList<QUuid>{named(m, QStringLiteral("Back to front")).id});
        // No dates and no milestone start: from today, a Friday.
        QCOMPARE(span("No dates at all"), std::pair(QDate(2027, 1, 1), QDate(2027, 1, 7)));
        QCOMPARE(named(m, QStringLiteral("Beta due")).start, QDate(2027, 1, 29));

        QCOMPARE(named(m, QStringLiteral("Shipped")).percentComplete, 1.0);
        QCOMPARE(named(m, QStringLiteral("Due only")).percentComplete, 0.25);
        QCOMPARE(m.resources.size(), 2);
        QCOMPARE(m.resources[0].name, QStringLiteral("Ana Reyes"));
        QCOMPARE(named(m, QStringLiteral("Shipped")).resourceIDs.size(), 2);
        QCOMPARE(named(m, QStringLiteral("Design the importer")).external->key, QStringLiteral("#1"));

        // Again: nothing new, and the project is exactly as it was.
        const ChartProject before = p;
        const auto again = GitLab::refresh(p, p.connections[0].id, GitLab::Fetched::fromJson(gitlabIssues()), kGitLabToday.addDays(9));
        QVERIFY(again.added.isEmpty() && again.updated.isEmpty() && again.clashes.isEmpty());
        QVERIFY(p == before);
        // Nor after a trip through a file.
        ChartProject reopened = *FileFormat::projectFromJson(FileFormat::projectToJson(p)).project;
        const auto third = GitLab::refresh(reopened, p.connections[0].id, GitLab::Fetched::fromJson(gitlabIssues()), kGitLabToday);
        QVERIFY(third.added.isEmpty() && third.updated.isEmpty() && third.clashes.isEmpty());
    }

    void gitlabChangesSettleWithTheChart()
    {
        ChartProject p = gitlabProject();
        const QUuid id = p.connections[0].id;
        QJsonArray issues = gitlabIssues();
        auto refresh = [&] { return GitLab::refresh(p, id, GitLab::Fetched::fromJson(issues), kGitLabToday); };
        auto set = [&](const char *title, const char *key, const QJsonValue &v) {
            for (int i = 0; i < issues.size(); ++i)
                if (QJsonObject o = issues[i].toObject(); o[QStringLiteral("title")].toString() == QLatin1String(title)) {
                    o[QLatin1String(key)] = v;
                    issues[i] = o;
                    return;
                }
            QFAIL(title);
        };
        auto item = [&](const char *name) -> GanttItem & { return *p.activeChart().find(named(p.activeChart(), QString::fromLatin1(name)).id); };
        refresh();

        // GitLab moved the due date while the chart renamed it: both stand, and neither clashes.
        item("Design the importer").name = QStringLiteral("Design the reader");
        set("Design the importer", "due_date", QStringLiteral("2027-01-12"));
        auto r = refresh();
        QCOMPARE(r.clashes.size(), 0);
        QCOMPARE(r.updated.size(), 1);
        QCOMPARE(item("Design the reader").finish(), QDate(2027, 1, 13));
        QCOMPARE(item("Design the reader").start, QDate(2027, 1, 4));

        // Both renamed it: the chart's stays until somebody chooses.
        set("Design the importer", "title", QStringLiteral("Design the CSV importer"));
        r = refresh();
        QCOMPARE(r.clashes.size(), 1);
        QCOMPARE(r.clashes[0].field, QStringLiteral("title"));
        QCOMPARE(refresh().clashes.size(), 1); // and it's found again
        ChartProject mine = p;
        GitLab::resolve(mine, r.clashes[0], false);
        QCOMPARE(GitLab::refresh(mine, id, GitLab::Fetched::fromJson(issues), kGitLabToday).clashes.size(), 0);
        QVERIFY(mine.activeChart().find(r.clashes[0].item)->name == QLatin1String("Design the reader"));
        GitLab::resolve(p, r.clashes[0], true);
        QCOMPARE(item("Design the CSV importer").external->key, QStringLiteral("#1"));
        QCOMPARE(refresh().clashes.size(), 0);

        // A guess isn't a change: a start that arrives replaces it, and the due date stands.
        set("Due only", "start_date", QStringLiteral("2027-01-06"));
        // Ticked off, closed, then reopened with no checklist.
        set("Start only", "state", QStringLiteral("closed"));
        r = refresh();
        QCOMPARE(r.clashes.size(), 0);
        QCOMPARE(item("Due only").start, QDate(2027, 1, 6));
        QCOMPARE(item("Due only").finish(), QDate(2027, 1, 16));
        QCOMPARE(item("Start only").percentComplete, 1.0);
        set("Start only", "state", QStringLiteral("opened"));
        refresh();
        QCOMPARE(item("Start only").percentComplete, 0.0);

        // A checklist is followed until somebody types a figure over it.
        const QJsonObject half{{QStringLiteral("count"), 4}, {QStringLiteral("completed_count"), 2}};
        const QJsonObject all{{QStringLiteral("count"), 4}, {QStringLiteral("completed_count"), 4}};
        set("Due only", "task_completion_status", half);
        refresh();
        QCOMPARE(item("Due only").percentComplete, 0.5);
        set("Due only", "task_completion_status", all);
        refresh();
        QCOMPARE(item("Due only").percentComplete, 1.0);
        QCOMPARE(GitLab::chartValue(p.activeChart(), item("Due only"), QStringLiteral("state")).toString(), QStringLiteral("opened"));
        item("Due only").percentComplete = 0.7;
        set("Due only", "task_completion_status", half);
        refresh();
        QCOMPARE(item("Due only").percentComplete, 0.7);

        // Somebody who isn't in GitLab stays on the task when its assignees change.
        const QUuid carol = p.activeChart().addResource(QStringLiteral("Carol"));
        item("Shipped").resourceIDs.push_back(carol);
        set("Shipped", "assignees", QJsonArray{});
        r = refresh();
        QCOMPARE(r.clashes.size(), 0);
        QCOMPARE(item("Shipped").resourceIDs, QVector<QUuid>{carol});
        QCOMPARE(item("Shipped").start, QDate(2027, 1, 5));

        // An issue that can't be found stays, marked.
        GitLab::Fetched gone;
        gone.notFound = {QStringLiteral("4207")};
        r = GitLab::refresh(p, id, gone, kGitLabToday);
        QCOMPARE(r.notFound, QList<QUuid>{item("No dates at all").id});
        QVERIFY(item("No dates at all").external->notFound);
        refresh();
        QVERIFY(!item("No dates at all").external->notFound);
    }

    void gitlabMilestonesHoldTheirIssues()
    {
        ChartProject p = gitlabProject();
        const QUuid id = p.connections[0].id;
        QJsonArray issues = gitlabIssues();
        const QJsonValue beta = issues[2][QStringLiteral("milestone")];
        auto refresh = [&] { return GitLab::refresh(p, id, GitLab::Fetched::fromJson(issues), kGitLabToday); };
        auto item = [&](const char *name) -> GanttItem & { return *p.activeChart().find(named(p.activeChart(), QString::fromLatin1(name)).id); };
        refresh();

        // Into Beta: at its foot, above its diamond, and nobody's row shared.
        QJsonObject someday = issues[1].toObject();
        someday[QStringLiteral("milestone")] = beta;
        issues[1] = someday;
        auto r = refresh();
        QCOMPARE(r.updated, QList<QUuid>{item("Someday").id});
        QCOMPARE(item("Someday").parent, item("Beta").id);
        QCOMPARE(item("Beta due").row, item("Someday").row + 1);
        QSet<int> rows;
        for (const GanttItem &it : p.activeChart().items)
            rows.insert(it.row);
        QCOMPARE(rows.size(), p.activeChart().items.size());

        // A person's own group inside a milestone is still that milestone.
        const QUuid group = Ops::group(p.activeChart(), {item("Due only").id, item("Start only").id});
        QCOMPARE(p.activeChart().find(group)->parent, item("Beta").id);
        QCOMPARE(GitLab::chartValue(p.activeChart(), item("Due only"), QStringLiteral("milestone")).toString(), QStringLiteral("71"));
        r = refresh();
        QVERIFY(r.updated.isEmpty() && r.clashes.isEmpty());

        // Dragged out here, while GitLab moved it elsewhere: that's a clash.
        item("Someday").parent = QUuid();
        someday[QStringLiteral("milestone")] = gitlabIssues()[1][QStringLiteral("milestone")];
        issues[1] = someday;
        r = refresh();
        QCOMPARE(r.clashes.size(), 1);
        GitLab::resolve(p, r.clashes[0], true);
        QCOMPARE(item("Someday").parent, item("Later").id);
        QCOMPARE(refresh().clashes.size(), 0);

        // Grouped by nothing, no summaries are made and moving a task means nothing.
        ChartProject flat = gitlabProject();
        flat.connections[0].options[QStringLiteral("groupBy")] = QStringLiteral("nothing");
        GitLab::refresh(flat, flat.connections[0].id, GitLab::Fetched::fromJson(gitlabIssues()), kGitLabToday);
        QCOMPARE(flat.activeChart().items.size(), 7);
    }

    // A task deleted from the chart isn't brought back, and one cut and pasted is.
    void gitlabRemembersWhatWasDeleted()
    {
        Document doc(gitlabProject());
        const QUuid id = doc.project().connections[0].id;
        auto refresh = [&] {
            GitLab::Result r;
            doc.applyProject(QStringLiteral("Refresh"), [&](ChartProject &p) {
                r = GitLab::refresh(p, id, GitLab::Fetched::fromJson(gitlabIssues()), kGitLabToday);
            });
            return r;
        };
        QCOMPARE(refresh().added.size(), 7);
        QCOMPARE(doc.undoStack()->count(), 1);
        refresh();
        QCOMPARE(doc.undoStack()->count(), 1); // nothing to undo

        const QUuid shipped = named(doc.model(), QStringLiteral("Shipped")).id;
        const QJsonObject cut = Ops::copySubset(doc.model(), {shipped});
        doc.apply(QStringLiteral("Delete"), [&](ChartModel &m) { Ops::deleteItems(m, {shipped}); });
        QCOMPARE(doc.project().connections[0].options[QStringLiteral("dismissed")].toArray(), QJsonArray{QStringLiteral("issue/4202")});
        QVERIFY(refresh().added.isEmpty());

        doc.apply(QStringLiteral("Paste"), [&](ChartModel &m) {
            Ops::pasteSubset(m, cut, 0, 0, [&](const ExternalRef &r) { return External::canKeep(doc.project(), r); });
        });
        QVERIFY(!doc.project().connections[0].options.contains(QStringLiteral("dismissed")));
        // Undone past the refresh, the next one offers the same again.
        while (doc.undoStack()->canUndo())
            doc.undoStack()->undo();
        QVERIFY(doc.model().items.isEmpty());
        QCOMPARE(refresh().added.size(), 7);
    }

    void gitlabMatchesByNameOnlyWhenItsPlain()
    {
        ChartProject p = gitlabProject();
        ChartModel &m = p.activeChart();
        for (const char *name : {"Design the importer", "Someday", "Someday"}) {
            GanttItem t = GanttItem::make(ItemKind::Task, QDate(2027, 1, 4), int(m.items.size()));
            t.name = QString::fromLatin1(name);
            t.duration = 5;
            m.items.push_back(t);
        }
        const auto fetched = GitLab::Fetched::fromJson(gitlabIssues());
        const auto matches = GitLab::nameMatches(p, p.connections[0].id, fetched);
        QCOMPARE(matches.size(), 1);
        QCOMPARE(matches[0].issue.id, QStringLiteral("4201"));
        const QUuid task = matches[0].item;
        GitLab::adopt(p, p.connections[0].id, matches);
        const auto r = GitLab::refresh(p, p.connections[0].id, fetched, kGitLabToday);
        QCOMPARE(r.added.size(), 6);
        QVERIFY(!r.added.contains(task));
        QCOMPARE(p.activeChart().find(task)->external->key, QStringLiteral("#1"));
    }

    // A due date nobody works on is drawn where the work ends, and isn't offered back.
    void gitlabWeekendDatesArentChanges()
    {
        ChartProject p = gitlabProject();
        QJsonObject issue = gitlabIssues()[6].toObject();
        issue[QStringLiteral("due_date")] = QStringLiteral("2027-01-10"); // a Sunday
        const auto fetched = GitLab::Fetched::fromJson({issue});
        GitLab::refresh(p, p.connections[0].id, fetched, kGitLabToday);
        const GanttItem &it = named(p.activeChart(), QStringLiteral("Design the importer"));
        QCOMPARE(it.finish(), QDate(2027, 1, 9));
        const QJsonObject synced = it.external->synced;
        QCOMPARE(synced[QStringLiteral("due")].toString(), QStringLiteral("2027-01-10"));
        QCOMPARE(External::settle(GitLab::chartValue(p.activeChart(), it, QStringLiteral("due")), QStringLiteral("2027-01-10"),
                                  synced[QStringLiteral("due")], synced[QStringLiteral("guessed")][QStringLiteral("due")]),
                 External::Outcome::Unchanged);
        const ChartProject before = p;
        GitLab::refresh(p, p.connections[0].id, fetched, kGitLabToday);
        QVERIFY(p == before);
    }

    // A fractional Mac day offset keeps its fraction when the project start moves, and is
    // renumbered so the item stays on the same calendar day.
    void projectStartShiftKeepsFractions()
    {
        QJsonObject item{{QStringLiteral("id"), QUuid::createUuid().toString(QUuid::WithoutBraces)},
                         {QStringLiteral("kind"), QStringLiteral("task")},
                         {QStringLiteral("name"), QStringLiteral("Half")},
                         {QStringLiteral("row"), 0},
                         {QStringLiteral("startDay"), 2.5},
                         {QStringLiteral("durationDays"), 1.5}};
        QJsonObject chart{{QStringLiteral("projectStart"), macInstant(kMonday)},
                          {QStringLiteral("projectEnd"), macInstant(kMonday.addMonths(3))},
                          {QStringLiteral("rowCount"), 12},
                          {QStringLiteral("items"), QJsonArray{item}},
                          {QStringLiteral("dependencies"), QJsonArray{}}};
        auto r = FileFormat::chartFromJson(chart);
        QVERIFY(r.chart);
        r.chart->projectStart = kMonday.addDays(-3);
        const QJsonObject out = FileFormat::chartToJson(*r.chart)[QStringLiteral("items")].toArray()[0].toObject();
        QCOMPARE(out[QStringLiteral("startDay")].toDouble(), 5.5);
        QCOMPARE(out[QStringLiteral("durationDays")].toDouble(), 1.5);
    }

    void legacyPortFileOpens()
    {
        ChartModel m = ChartModel::makeNew(kMonday);
        const auto a = task(m, 2, 4);
        QJsonArray items{FileFormat::Legacy::itemToJson(a)};
        QJsonObject root{{QStringLiteral("formatVersion"), 1},
                         {QStringLiteral("projectStart"), kMonday.toString(Qt::ISODate)},
                         {QStringLiteral("projectEnd"), kMonday.addMonths(3).toString(Qt::ISODate)},
                         {QStringLiteral("items"), items},
                         {QStringLiteral("dependencies"), QJsonArray{}}};
        const auto r = FileFormat::projectFromJson(root);
        QVERIFY2(r.project, qPrintable(r.error));
        QCOMPARE(r.project->sheets.size(), 1);
        QCOMPARE(r.project->activeChart().items.size(), 1);
        QCOMPARE(r.project->activeChart().items[0].start, kMonday.addDays(2));
        QCOMPARE(r.project->activeChart().items[0].duration, 4);
    }

    void tabsFollowTheMacRules()
    {
        ChartProject p = ChartProject::make(ChartModel::makeNew(kMonday));
        const QUuid first = p.activeSheetID;
        QVERIFY(!p.removeSheet(first)); // never empty
        const QUuid second = p.addSheet();
        QCOMPARE(p.sheets[1].name, QStringLiteral("Chart 2"));
        QCOMPARE(p.activeSheetID, second);
        QCOMPARE(p.activeChart().projectStart, kMonday);
        QVERIFY(!p.renameSheet(second, QStringLiteral("   ")));
        QVERIFY(p.renameSheet(second, QStringLiteral("Plan")));
        const auto copy = p.duplicateSheet(second);
        QVERIFY(copy);
        QCOMPARE(p.sheets[2].name, QStringLiteral("Plan copy"));
        p.duplicateSheet(second);
        QCOMPARE(p.sheets[2].name, QStringLiteral("Plan copy 2"));
        QVERIFY(p.moveSheet(first, 99));
        QCOMPARE(p.sheets.last().id, first);
        p.activeSheetID = second;
        QVERIFY(p.removeSheet(second));
        QCOMPARE(p.sheets[0].name, QStringLiteral("Plan copy 2")); // slid into its place
        QCOMPARE(p.activeSheetID, p.sheets[0].id);
    }

    void undoBringsBackTheTabItWasMadeOn()
    {
        ChartProject p = ChartProject::make(ChartModel::makeNew(kMonday));
        const QUuid first = p.activeSheetID;
        const QUuid second = p.addSheet();
        Document doc(p);
        doc.apply(QStringLiteral("Add Task"), [](ChartModel &m) { task(m, 0, 2); });
        QCOMPARE(doc.model().items.size(), 1);
        doc.setActiveSheet(first);
        QCOMPARE(doc.model().items.size(), 0);
        QCOMPARE(doc.undoStack()->count(), 1); // switching tabs isn't an undo step
        doc.undoStack()->undo();
        QCOMPARE(doc.project().activeSheetID, second);
        QCOMPARE(doc.model().items.size(), 0);
    }

    // A text box, callout, or arrow keeps its width in points whatever the horizontal zoom,
    // as on the Mac, and the file stores exactly that width.
    void annotationWidthIgnoresZoom()
    {
        ChartModel m = ChartModel::makeNew(kMonday);
        GanttItem box = GanttItem::make(ItemKind::TextBox, kMonday, 0);
        box.widthPoints = 520;
        m.items.push_back(box);
        m.zoom = 0.35;
        QCOMPARE(Geometry::frame(box, ChartMetrics::forModel(m)).width(), 520.0);
        m.zoom = 2;
        QCOMPARE(Geometry::frame(box, ChartMetrics::forModel(m)).width(), 520.0);

        const QJsonObject out = FileFormat::chartToJson(m)[QStringLiteral("items")].toArray()[0].toObject();
        QCOMPARE(out[QStringLiteral("widthPoints")].toDouble(), 520.0);
        QCOMPARE(out[QStringLiteral("heightRows")].toDouble(), 1.0);
        const auto back = FileFormat::chartFromJson(FileFormat::chartToJson(m));
        QVERIFY(back.chart);
        QCOMPARE(back.chart->items[0].widthPoints, 520.0);
    }

    // The port's old files kept annotation widths in days and heights in whole rows, at
    // its old 24-by-28 scale.
    void legacyAnnotationSizesConvert()
    {
        QJsonObject old{{QStringLiteral("kind"), QStringLiteral("textBox")},
                        {QStringLiteral("start"), kMonday.toString(Qt::ISODate)},
                        {QStringLiteral("duration"), 6},
                        {QStringLiteral("heightRows"), 3.0}};
        const auto it = FileFormat::Legacy::itemFromJson(old);
        QVERIFY(it);
        QCOMPARE(it->widthPoints, 144.0);            // 6 days × 24
        QCOMPARE(it->duration, 0);
        QCOMPARE(it->heightRows, 3.0 * 28 / (0.7 * 44)); // same height on the page
        // And a copy on the clipboard today round-trips as it is.
        const auto again = FileFormat::Legacy::itemFromJson(FileFormat::Legacy::itemToJson(*it));
        QVERIFY(again);
        QCOMPARE(again->widthPoints, it->widthPoints);
        QCOMPARE(again->heightRows, it->heightRows);
    }

    void effortDrivenDurationsFollowTheWorkCalendar()
    {
        ChartModel m = ChartModel::makeNew(kMonday);
        GanttItem t = GanttItem::make(ItemKind::Task, kMonday, 0);
        t.allocatedHours = 40;
        QCOMPARE(m.effortDrivenDuration(t), std::optional<int>(5)); // nobody on it: one assumed full-timer
        t.start = kMonday.addDays(3);                                // Thursday
        QCOMPARE(m.effortDrivenDuration(t), std::optional<int>(7)); // the weekend inside stretches it
        t.start = kMonday.addDays(5);                                // Saturday
        t.allocatedHours = 8;
        QCOMPARE(m.effortDrivenDuration(t), std::optional<int>(3)); // Sat, Sun, Mon

        const QUuid a = m.addResource(QStringLiteral("Alice"));
        const QUuid b = m.addResource();
        QCOMPARE(m.findResource(b)->name, QStringLiteral("Resource"));
        t.start = kMonday;
        t.allocatedHours = 40;
        t.resourceIDs = {a, b};
        QCOMPARE(m.effortDrivenDuration(t), std::optional<int>(3)); // ceil(40 / 16)
        m.findResource(b)->availability = 3;                        // a three-person team
        QCOMPARE(m.effortDrivenDuration(t), std::optional<int>(2)); // ceil(40 / 32)
        m.findResource(a)->workCalendar.workingWeekdays.clear();
        m.findResource(b)->workCalendar.workingWeekdays.clear();
        QCOMPARE(m.effortDrivenDuration(t), std::optional<int>()); // can't work: left alone

        Resource team, person;
        team.name = QStringLiteral("Build Team");
        person.name = QStringLiteral("alice");
        QCOMPARE(team.initials(), QStringLiteral("BT"));
        QCOMPARE(person.initials(), QStringLiteral("AL"));
    }

    void effortChangesRescheduleSuccessors()
    {
        ChartModel m = ChartModel::makeNew(kMonday);
        const auto a = task(m, 0, 5), b = task(m, 5, 3, 1);
        link(m, a.id, b.id);
        const QUuid alice = m.addResource(QStringLiteral("Alice"));
        m.allocate(alice, a.id);
        m.find(a.id)->allocatedHours = 80; // ten working days
        Scheduler::normalize(m);
        QCOMPARE(m.find(a.id)->duration, 12);
        QCOMPARE(m.find(b.id)->start, kMonday.addDays(12));

        m.removeResource(alice);
        QVERIFY(m.find(a.id)->resourceIDs.isEmpty());
        m.allocate(alice, a.id); // gone: ignored
        QVERIFY(m.find(a.id)->resourceIDs.isEmpty());
    }

    // The sample's effort-driven tasks were sized by the Mac; the port's rule has to land
    // on the same spans.
    void effortDrivenSpansMatchTheMac()
    {
        auto r = FileFormat::load(sample());
        QVERIFY(r.project);
        ChartModel m = r.project->sheets[0].chart;
        int checked = 0;
        for (const GanttItem &it : m.items) {
            if (!it.isEffortDriven())
                continue;
            QCOMPARE(m.effortDrivenDuration(it), std::optional<int>(int(it.source[QStringLiteral("durationDays")].toDouble())));
            ++checked;
        }
        QVERIFY(checked > 0);
        QCOMPARE(m.resources.size(), 7);
    }

    // The Mac preview's scenario: Ana on two tasks at once over the first week, a three-person
    // team, and a half-time resource who works weekends.
    void utilisationCountsPerResourcePerDay()
    {
        ChartModel m = ChartModel::makeNew(kMonday);
        const QUuid ana = m.addResource(QStringLiteral("Ana"));
        const QUuid team = m.addResource(QStringLiteral("Platform Team"));
        const QUuid sam = m.addResource(QStringLiteral("Sam"));
        m.findResource(team)->availability = 3;
        m.findResource(sam)->availability = 0.5;
        m.findResource(sam)->workCalendar = WorkCalendar{{1, 2, 3, 4, 5, 6, 7}, 6};
        const auto design = task(m, 0, 5), review = task(m, 0, 5, 1), build = task(m, 5, 9, 2);
        m.find(design.id)->resourceIDs = {ana, team};
        m.find(review.id)->resourceIDs = {ana};
        m.find(build.id)->resourceIDs = {team, sam};

        const auto u = ResourceUtilization::compute(m, kMonday, 14);
        QCOMPARE(u.days.size(), 14);
        // Monday: Ana twice (16h against her 8), the team once (24h).
        QCOMPARE(u.days[0].total(), 40.0);
        QCOMPARE(u.days[0].segments[0].excess(), 8.0);
        QVERIFY(u.days[0].isOverAllocated());
        // Capacity counts idle resources too: 8 + 24 + 3.
        QCOMPARE(u.days[0].capacity, 35.0);
        // Saturday: only Sam works, so capacity drops to his 3h, and his build task wants him.
        QCOMPARE(u.days[5].capacity, 3.0);
        QCOMPARE(u.days[5].total(), 3.0);
        QVERIFY(!u.days[5].isOverAllocated());
        QCOMPARE(u.legend.size(), 3);
        QVERIFY(u.legend[0].isOverallocated);
        QVERIFY(!u.legend[1].isOverallocated);
        QCOMPARE(u.peakSummary(), QStringLiteral("peak 40h · over-allocated"));
        QCOMPARE(u.gridStep(), 16.0); // the smallest rung covering a quarter of 40
        QCOMPARE(u.axisMaximum(), 48.0);

        m.resourceGraphUnit = ResourceGraphUnit::FullTimeEquivalents;
        const auto fte = ResourceUtilization::compute(m, kMonday, 14);
        QCOMPARE(fte.days[0].total(), 5.0); // Ana twice, plus a team of three
        QCOMPARE(ResourceUtilization::label(ResourceGraphUnit::FullTimeEquivalents, 1.5), QStringLiteral("1.5"));
        QCOMPARE(ResourceUtilization::label(ResourceGraphUnit::HoursPerDay, 16), QStringLiteral("16h"));
    }

    void levellingPacksDoubleBookingsAndClosesGaps()
    {
        ChartModel m = ChartModel::makeNew(kMonday);
        const QUuid ana = m.addResource(QStringLiteral("Ana"));
        const auto a = task(m, 0, 3), b = task(m, 0, 2, 1), c = task(m, 14, 2, 2), idle = task(m, 0, 4, 3);
        for (const auto *t : {&a, &b, &c})
            m.find(t->id)->resourceIDs = {ana};
        const auto outcome = ResourceLeveling::level(m);
        QCOMPARE(outcome.considered, 3);            // the unallocated task isn't levelled
        QCOMPARE(m.find(a.id)->start, kMonday);     // longer of the two Monday starts claims first
        QCOMPARE(m.find(b.id)->start, kMonday.addDays(3));
        QCOMPARE(m.find(c.id)->start, kMonday.addDays(7)); // Fri would span the weekend: next free working start
        QCOMPARE(m.find(idle.id)->start, kMonday);
        QVERIFY(outcome.unresolved.isEmpty());
        QVERIFY(!ResourceUtilization::compute(m, kMonday, 30).hasOverAllocation());
    }

    void levellingKeepsFloorsAndScope()
    {
        ChartModel m = ChartModel::makeNew(kMonday);
        const QUuid ana = m.addResource(QStringLiteral("Ana"));
        const auto a = task(m, 0, 3), b = task(m, 0, 3, 1), after = task(m, 3, 2, 2), outside = task(m, 7, 2, 3);
        link(m, a.id, after.id);
        for (const auto *t : {&a, &b, &after, &outside})
            m.find(t->id)->resourceIDs = {ana};
        // Only b and after are in scope: a and outside stay put, their days booked before
        // anything is placed.
        const QSet<QUuid> scope{b.id, after.id};
        ResourceLeveling::level(m, &scope);
        QCOMPARE(m.find(a.id)->start, kMonday);
        QCOMPARE(m.find(outside.id)->start, kMonday.addDays(7));
        // b can't start before the scope's own earliest start (Monday) nor clash with a (Mon-Wed).
        QCOMPARE(m.find(b.id)->start, kMonday.addDays(3));
        // after is behind a (FS) and can't share Ana's Thursday and Friday with b.
        QVERIFY(m.find(after.id)->start >= m.find(a.id)->finish());
        // Nor Ana's next Monday and Tuesday, which outside holds though it starts later than
        // after does (the Mac's levellingASelectionKeepsClearOfTheRest pins the same case).
        QCOMPARE(m.find(after.id)->start, kMonday.addDays(9));
        QVERIFY(!ResourceUtilization::compute(m, kMonday, 30).hasOverAllocation());
    }

    void levellingTheSampleLeavesNobodyDoubleBooked()
    {
        auto r = FileFormat::load(sample());
        QVERIFY(r.project);
        ChartModel m = r.project->sheets[0].chart;
        Scheduler::normalize(m);
        const QDate origin = m.projectStart.addDays(-30);
        QVERIFY(ResourceUtilization::compute(m, origin, 600).hasOverAllocation()); // as drawn
        const auto outcome = ResourceLeveling::level(m);
        Scheduler::normalize(m);
        QVERIFY(outcome.didMoveAnything());
        QVERIFY(outcome.unresolved.isEmpty());
        QVERIFY(!ResourceUtilization::compute(m, origin, 900).hasOverAllocation());
        for (const Dependency &d : m.dependencies) {
            const GanttItem *to = m.find(d.to);
            const auto floor = ResourceLeveling::dependencyFloor(m, *to);
            QVERIFY(floor && to->start >= *floor);
        }
    }

    // Everything a schedule is survives export and import in both formats; decorations don't.
    void interchangeRoundTripsTheSample_data()
    {
        QTest::addColumn<int>("format");
        QTest::newRow("csv") << int(Interchange::Format::Csv);
        QTest::newRow("mspdi") << int(Interchange::Format::Mspdi);
    }

    void interchangeRoundTripsTheSample()
    {
        QFETCH(int, format);
        auto r = FileFormat::load(sample());
        QVERIFY(r.project);
        ChartModel original = r.project->sheets[0].chart;
        Scheduler::normalize(original);
        const auto f = Interchange::Format(format);
        const auto back = Interchange::decode(Interchange::encode(original, f), f);
        QVERIFY2(back.chart, qPrintable(back.error));
        const ChartModel &m = *back.chart;

        const auto schedule = [](const ChartModel &c) {
            QVector<const GanttItem *> out;
            for (const GanttItem &it : c.items)
                if (Kinds::isSchedule(it.kind))
                    out.push_back(&it);
            return out;
        };
        const auto before = schedule(original), after = schedule(m);
        QCOMPARE(after.size(), before.size());
        QCOMPARE(m.items.size(), after.size()); // no decorations came through
        QCOMPARE(m.dependencies.size(), original.dependencies.size());
        QCOMPARE(m.resources.size(), original.resources.size());

        QHash<QString, const GanttItem *> byName;
        for (const GanttItem *it : before)
            byName.insert(it->name + QString::number(int(it->kind)) + it->start.toString(Qt::ISODate), it);
        int allocated = 0, effort = 0, baselined = 0;
        for (const GanttItem *it : after) {
            const GanttItem *o = byName.value(it->name + QString::number(int(it->kind)) + it->start.toString(Qt::ISODate));
            QVERIFY2(o, qPrintable(it->name));
            QCOMPARE(it->finish(), o->finish());
            QCOMPARE(std::lround(it->percentComplete * 100), std::lround(o->percentComplete * 100));
            QCOMPARE(it->allocatedHours, o->allocatedHours);
            QCOMPARE(it->hasBaseline(), o->hasBaseline());
            QCOMPARE(it->notes, o->notes);
            QStringList a, b;
            for (const Resource *res : m.assignedResources(*it))
                a << res->name;
            for (const Resource *res : original.assignedResources(*o))
                b << res->name;
            QCOMPARE(a, b);
            const GanttItem *p1 = m.find(it->parent), *p2 = original.find(o->parent);
            QCOMPARE(p1 ? p1->name : QString(), p2 ? p2->name : QString());
            allocated += !a.isEmpty();
            effort += it->isEffortDriven();
            baselined += it->hasBaseline();
        }
        QVERIFY(allocated > 0 && effort > 0);
        for (const Resource &res : m.resources) {
            const auto it = std::find_if(original.resources.begin(), original.resources.end(),
                                         [&](const Resource &o) { return o.name == res.name; });
            QVERIFY(it != original.resources.end());
            QCOMPARE(res.availability, it->availability);
            // Only MSPDI has somewhere to keep a work calendar.
            if (f == Interchange::Format::Mspdi)
                QCOMPARE(res.workCalendar, it->workCalendar);
        }
    }

    void csvReadsWhatPeopleActuallyWrite()
    {
        const QByteArray csv = "Task ID,Title,Level,Start Date,Due,Effort,Assigned To,Depends On,Progress,Comments\r\n"
                               "1,Build phase,1,2026-01-05,2026-01-23,,,,33%,\r\n"
                               "2,Design,2,01/05/2026,01/09/2026,40h,Alice,,1.0,\"First cut, reviewed\r\nby Bob\"\r\n"
                               "3,Implement,2,2026-01-12,,,Build Team[300%]; Alice,2FS+3d,0.5,\r\n"
                               "\r\n"
                               "4,Ship,1,2026-01-26,2026-01-26,,,3,,\r\n";
        QString error;
        const auto p = Interchange::Csv::read(csv, error);
        QVERIFY2(error.isEmpty(), qPrintable(error));
        QCOMPARE(p.tasks.size(), 4);
        QCOMPARE(p.tasks[1].start, QDate(2026, 1, 5));            // month-first slashes
        QCOMPARE(p.tasks[1].workHours, std::optional<double>(40)); // unit suffix
        QCOMPARE(p.tasks[1].notes, QStringLiteral("First cut, reviewed\r\nby Bob"));
        QCOMPARE(p.tasks[1].percentComplete, 1.0);                 // a bare 1 is one percent
        QCOMPARE(p.tasks[2].percentComplete, 50.0);                // a fraction
        QCOMPARE(p.tasks[2].finish, p.tasks[2].start);             // no finish or duration: one day
        QCOMPARE(p.tasks[2].predecessors.size(), 1);               // lag dropped
        QCOMPARE(p.resources.size(), 2);
        QCOMPARE(p.resources[1].availability, 3.0);

        const ChartModel m = Interchange::chart(p);
        // Nesting from indentation alone: Build phase becomes a summary over its children.
        QCOMPARE(m.items[0].kind, ItemKind::Summary);
        QCOMPARE(m.items[1].parent, m.items[0].id);
        QCOMPARE(m.items[3].parent, QUuid());
        QCOMPARE(m.dependencies.size(), 2);

        QString noName;
        Interchange::Csv::read("Start,Finish\r\n2026-01-01,2026-01-02\r\n", noName);
        QVERIFY(noName.contains(QStringLiteral("task-name column")));
    }

    void mspdiReadsFilesWithAndWithoutItsNamespace()
    {
        const QByteArray body = "<Tasks><Task><UID>0</UID><Name>Project</Name><Start>2026-01-05T08:00:00</Start></Task>"
                                "<Task><UID>1</UID><Name>A</Name><OutlineLevel>1</OutlineLevel><Start>2026-01-05T08:00:00</Start>"
                                "<Finish>2026-01-10T00:00:00</Finish><Type>1</Type><Work>PT40H0M0S</Work></Task>"
                                "<Task><UID>2</UID><Name>B</Name><OutlineLevel>1</OutlineLevel><Start>2026-01-12T08:00:00</Start>"
                                "<Finish>2026-01-16T17:00:00</Finish><EffortDriven>1</EffortDriven><Work>P5D</Work>"
                                "<PredecessorLink><PredecessorUID>1</PredecessorUID><Type>3</Type><LinkLag>4800</LinkLag></PredecessorLink>"
                                "</Task></Tasks>";
        for (const QByteArray &root : {QByteArray("<Project xmlns=\"http://schemas.microsoft.com/project\">"),
                                       QByteArray("<Project>"), QByteArray("<p:Project xmlns:p=\"http://schemas.microsoft.com/project\">")}) {
            QByteArray doc = root + body + (root.startsWith("<p:") ? "</p:Project>" : "</Project>");
            if (root.startsWith("<p:"))
                doc.replace("<Task", "<p:Task").replace("</Task", "</p:Task");
            QString error;
            const auto p = Interchange::Mspdi::read(doc, error);
            QVERIFY2(error.isEmpty(), qPrintable(error));
            QCOMPARE(p.tasks.size(), 2);                              // UID 0, the project row, skipped
            QCOMPARE(p.tasks[0].finish, QDate(2026, 1, 9));           // midnight finish stepped back
            QCOMPARE(p.tasks[0].workHours, std::optional<double>());  // fixed duration: <Work> ignored
            QCOMPARE(p.tasks[1].workHours, std::optional<double>(40)); // effort-driven: 5 eight-hour days
            QCOMPARE(p.tasks[1].predecessors.first().type, DependencyType::StartToStart);
        }
        QString error;
        Interchange::Mspdi::read("<Schedule/>", error);
        QVERIFY(error.contains(QStringLiteral("<Project>")));
    }

    void lagIsExported_data()
    {
        QTest::addColumn<int>("format");
        QTest::newRow("csv") << int(Interchange::Format::Csv);
        QTest::newRow("mspdi") << int(Interchange::Format::Mspdi);
    }

    // Each link's lag is exported in working days, as MS Project writes one, and the dates
    // alone bring it back. The Mac's lagIsExported.
    void lagIsExported()
    {
        QFETCH(int, format);
        const auto f = Interchange::Format(format);
        ChartModel m = ChartModel::makeNew(kMonday);
        m.items.clear();
        const auto a = task(m, 0, 5), b = task(m, 9, 3, 1);
        m.items[0].name = QStringLiteral("A");
        m.items[1].name = QStringLiteral("B");
        link(m, a.id, b.id);
        Scheduler::normalize(m);
        const QByteArray data = Interchange::encode(m, f);
        QVERIFY(data.contains(f == Interchange::Format::Csv ? QByteArray("FS+2d") : QByteArray("<LinkLag>9600</LinkLag>")));
        const auto back = Interchange::decode(data, f);
        QVERIFY2(back.chart, qPrintable(back.error));
        const auto bBack = std::find_if(back.chart->items.cbegin(), back.chart->items.cend(),
                                        [](const GanttItem &it) { return it.name == QLatin1String("B"); });
        QVERIFY(bBack != back.chart->items.cend());
        QCOMPARE(bBack->start, kMonday.addDays(9));
        QCOMPARE(back.chart->dependencies.size(), 1);
        QCOMPARE(back.chart->lagDays(back.chart->dependencies[0]), std::optional<int>(2));
    }

    // The Mac preview's chart: two routes from Kickoff to Launch.
    void criticalPathFollowsTheLongRoute()
    {
        ChartModel m = ChartModel::makeNew(kMonday);
        auto add = [&](ItemKind kind, int start, int duration, int row) {
            GanttItem it = GanttItem::make(kind, kMonday.addDays(start), row);
            it.duration = duration;
            m.items.push_back(it);
            return it.id;
        };
        const QUuid kickoff = add(ItemKind::Milestone, 0, 0, 0), design = add(ItemKind::Task, 0, 5, 1),
                    build = add(ItemKind::Task, 5, 10, 2), test = add(ItemKind::Task, 15, 4, 3),
                    docs = add(ItemKind::Task, 5, 7, 4), review = add(ItemKind::Task, 8, 2, 5),
                    launch = add(ItemKind::Milestone, 19, 0, 6);
        link(m, kickoff, design);
        link(m, design, build);
        link(m, build, test);
        link(m, test, launch);
        link(m, design, docs);
        link(m, docs, launch);
        link(m, design, review);
        Scheduler::normalize(m);

        const auto a = CriticalPathAnalysis::compute(m);
        for (const QUuid &id : {kickoff, design, build, test, launch})
            QVERIFY(a.isCritical(id));
        QCOMPARE(a.slack(docs), std::optional<int>(7));
        QCOMPARE(a.slack(review), std::optional<int>(9));
        QCOMPARE(a.finish, std::optional<QDate>(kMonday.addDays(19)));
        auto depID = [&](const QUuid &from, const QUuid &to) {
            for (const Dependency &d : m.dependencies)
                if (d.from == from && d.to == to)
                    return d.id;
            return QUuid();
        };
        QVERIFY(a.criticalDependencies.contains(depID(build, test)));
        QVERIFY(a.criticalDependencies.contains(depID(kickoff, design)));
        QVERIFY(!a.criticalDependencies.contains(depID(docs, launch)));   // slack in it
        QVERIFY(!a.criticalDependencies.contains(depID(design, review))); // critical ends, but a gap
        QCOMPARE(a.criticalDependencies.size(), 4);
    }

    void baselineRecordsThePlanAndReadsSlip()
    {
        ChartModel m = ChartModel::makeNew(kMonday);
        const auto a = task(m, 0, 5), b = task(m, 5, 3, 1);
        GanttItem ms = GanttItem::make(ItemKind::Milestone, kMonday.addDays(10), 2);
        m.items.push_back(ms);
        link(m, a.id, b.id);
        QCOMPARE(Baseline::summaryText(m), QStringLiteral("Set a baseline to record today's plan, then see how the schedule moves from it."));
        Baseline::set(m, nullptr, QDateTime(kMonday, QTime(9, 0)));
        QVERIFY(m.hasBaseline());
        QCOMPARE(Baseline::variance(*m.find(a.id))->finish, 0);

        // a slips three days; b follows it. Moving the whole project later reads as slip too.
        m.find(a.id)->duration = 8;
        Scheduler::normalize(m);
        QCOMPARE(Baseline::variance(*m.find(a.id))->finish, 3);
        QCOMPARE(Baseline::variance(*m.find(b.id))->finish, 3);
        QCOMPARE(Baseline::Variance::describe(3), QStringLiteral("3 days late"));
        QCOMPARE(Baseline::Variance::describe(-1), QStringLiteral("1 day early"));
        const auto s = Baseline::summary(m);
        QCOMPARE(s.baselined, 3);
        QCOMPARE(s.late, 2);
        // b now finishes on day 11, a day past the milestone that was planned to finish last.
        QCOMPARE(s.projectFinishVariance, std::optional<int>(1));

        // Work added later has none, and reads as unplanned rather than on time.
        const auto added = task(m, 2, 2, 3);
        QVERIFY(!Baseline::variance(*m.find(added.id)));

        // The baseline survives the file, and clearing it forgets when it was set.
        const auto back = FileFormat::chartFromJson(FileFormat::chartToJson(m));
        QVERIFY(back.chart);
        QCOMPARE(back.chart->find(a.id)->baselineFinish, m.find(a.id)->baselineFinish);
        QCOMPARE(back.chart->baselineSetAt, m.baselineSetAt);
        Baseline::clear(m);
        QVERIFY(!m.hasBaseline() && !m.baselineSetAt);
    }

    // Several baselines (docs/spec/baselines.md): the cases of the Mac's BaselineTests.
    void baselinesAChartsOnlyOneIsSavedAsItAlwaysWas()
    {
        ChartModel m = replanned();
        Baseline::clear(m);
        Baseline::clear(m);
        QVERIFY(!m.hasBaseline() && m.baselines.isEmpty() && !m.baselineSetAt);
        Baseline::add(m, {}, nullptr, kKickoffSet);
        QVERIFY(m.hasBaseline() && m.baselines.isEmpty());
        QCOMPARE(baselineNames(m), QStringList{"Baseline"});
        QVERIFY(!FileFormat::chartToJson(m).contains("baselines"));
    }

    void baselinesAddingOneKeepsTheOthers()
    {
        ChartModel m = replanned();
        QCOMPARE(baselineNames(m), (QStringList{"Kickoff", "Replan"}));
        QCOMPARE(comparedName(m), QStringLiteral("Replan"));
        QCOMPARE(finishVariance(m), 0);
        const ChartModel before = m;

        compareNth(m, 0);
        QCOMPARE(comparedName(m), QStringLiteral("Kickoff"));
        QCOMPARE(m.baselineSetAt, kKickoffSet);
        QCOMPARE(finishVariance(m), 2);
        QCOMPARE(baselineNames(m), (QStringList{"Kickoff", "Replan"})); // the order they were added

        // Back again, with nothing lost on the way.
        compareNth(m, 1);
        QVERIFY(m == before);
    }

    void baselinesUpdatingChangesOnlyTheOneCompared()
    {
        ChartModel m = replanned();
        m.items[0].start = kMonday.addDays(4);
        Baseline::set(m, nullptr, kThirdSet);
        QCOMPARE(finishVariance(m), 0);
        compareNth(m, 0);
        QCOMPARE(finishVariance(m), 4);
    }

    void baselinesWorkAddedLaterHasNoneInTheEarlierOne()
    {
        ChartModel m = replanned();
        GanttItem extra = GanttItem::make(ItemKind::Task, kMonday.addDays(3), 2);
        extra.name = "Extra";
        extra.duration = 1;
        m.items.push_back(extra);
        Baseline::add(m, {}, nullptr, kThirdSet);
        QCOMPARE(comparedName(m), QStringLiteral("Baseline 3"));
        QCOMPARE(finishVariance(m, "Extra"), 0);
        compareNth(m, 0);
        QCOMPARE(finishVariance(m, "Extra"), std::nullopt);
    }

    void baselinesClearingComparesWithTheLatestLeft()
    {
        ChartModel m = replanned();
        Baseline::add(m, {}, nullptr, kThirdSet);
        compareNth(m, 0);
        Baseline::clear(m);
        QCOMPARE(baselineNames(m), (QStringList{"Replan", "Baseline 3"}));
        QCOMPARE(comparedName(m), QStringLiteral("Baseline 3"));

        // One not compared goes without disturbing the one that is.
        Baseline::remove(m, Baseline::all(m)[0].id);
        QCOMPARE(baselineNames(m), QStringList{"Baseline 3"});
        // Clearing some items leaves the baseline for the rest.
        const QSet<QUuid> build{m.items[0].id};
        Baseline::clear(m, &build);
        QCOMPARE(finishVariance(m), std::nullopt);
        QCOMPARE(finishVariance(m, "Launch"), 0);
    }

    void baselinesNamesStayApart()
    {
        ChartModel m = ChartModel::makeNew(kMonday);
        task(m, 0, 5);
        Baseline::set(m);
        Baseline::add(m);
        QCOMPARE(baselineNames(m), (QStringList{"Baseline 1", "Baseline 2"}));
        Baseline::rename(m, Baseline::all(m)[0].id, "baseline 2");
        QCOMPARE(baselineNames(m), (QStringList{"baseline 3", "Baseline 2"}));
        Baseline::rename(m, Baseline::all(m)[0].id, "   ");
        QCOMPARE(Baseline::all(m)[0].name, QStringLiteral("baseline 3"));
        Baseline::add(m, "Kickoff");
        Baseline::add(m, "Kickoff");
        QCOMPARE(baselineNames(m), (QStringList{"baseline 3", "Baseline 2", "Kickoff", "Kickoff 2"}));
        QCOMPARE(Baseline::named(m, " KICKOFF ")->name, QStringLiteral("Kickoff"));
    }

    void baselinesTheOnlyOneCanBeNamed()
    {
        ChartModel m = ChartModel::makeNew(kMonday);
        const QUuid id = task(m, 0, 5).id;
        Baseline::set(m, nullptr, kKickoffSet);
        Baseline::rename(m, Baseline::all(m)[0].id, "Kickoff");
        QCOMPARE(baselineNames(m), QStringList{"Kickoff"});
        QCOMPARE(m.baselineSetAt, kKickoffSet);
        QCOMPARE(Baseline::variance(*m.find(id))->finish, 0);
    }

    void baselinesCommandsAreOneStepAndShowThem()
    {
        ChartModel m = replanned();
        const QUuid first = Baseline::all(m)[0].id, second = Baseline::all(m)[1].id;
        QVERIFY(!ChartCommand::compareBaseline(QUuid::createUuid()).run(m));
        const auto compared = ChartCommand::compareBaseline(first).run(m);
        QVERIFY(compared);
        QCOMPARE(compared->actionName, QStringLiteral("Compare Baseline"));
        QVERIFY(compared->chart.showsBaseline);
        QVERIFY(!ChartCommand::compareBaseline(first).run(compared->chart));
        const auto deleted = ChartCommand::deleteBaseline(second).run(compared->chart);
        QVERIFY(deleted);
        QCOMPARE(baselineNames(deleted->chart), QStringList{"Kickoff"});
        m.items.clear();
        QVERIFY(!ChartCommand::addBaseline().run(m));
    }

    void baselinesAreSavedWithTheChart()
    {
        const ChartModel m = replanned();
        ChartModel back = savedAndRead(m);
        QCOMPARE(baselineNames(back), baselineNames(m));
        QCOMPARE(back.baselineSetAt, m.baselineSetAt);
        QCOMPARE(back.items[0].baselineStart, m.items[0].baselineStart);
        QCOMPARE(back.items[0].baselineFinish, m.items[0].baselineFinish);
        for (int i = 0; i < 2; ++i) {
            QCOMPARE(back.baselines[i].id, m.baselines[i].id);
            QCOMPARE(back.baselines[i].setAt, m.baselines[i].setAt);
            QVERIFY(back.baselines[i].spans == m.baselines[i].spans);
        }
        // The Mac's keys, the one compared having no items of its own.
        const QJsonArray saved = FileFormat::chartToJson(m).value("baselines").toArray();
        QCOMPARE(saved[0].toObject().keys(), (QStringList{"id", "items", "name", "setAt"}));
        QCOMPARE(saved[0]["items"][0].toObject().keys(), (QStringList{"finish", "id", "start"}));
        QCOMPARE(saved[1].toObject().keys(), (QStringList{"id", "name"}));
        // Read and saved untouched, it's the same file; and choosing the other is saved too.
        QCOMPARE(FileFormat::chartToJson(back).value("baselines").toArray(), saved);
        compareNth(back, 0);
        back = savedAndRead(back);
        QCOMPARE(comparedName(back), QStringLiteral("Kickoff"));
        QCOMPARE(finishVariance(back), 2);
    }

    // An app that knows of one baseline sees the one compared, and leaves the others in the
    // file.
    void baselinesAnEarlierAppsClearingLeavesTheOthers()
    {
        const ChartModel m = baselinesEdited(replanned(), [](QJsonObject &json) {
            json.remove("baselineSetAt");
            QJsonArray items = json.value("items").toArray();
            for (int i = 0; i < items.size(); ++i) {
                QJsonObject item = items[i].toObject();
                item.remove("baselineStart");
                item.remove("baselineFinish");
                items[i] = item;
            }
            json["items"] = items;
        });
        QCOMPARE(baselineNames(m), QStringList{"Kickoff"});
        QCOMPARE(finishVariance(m), 2);
    }

    void baselinesAFileWithNoneMarkedComparedIsRepaired()
    {
        const ChartModel m = baselinesEdited(replanned(), [](QJsonObject &json) {
            QJsonArray kept;
            for (const QJsonValue &b : json.value("baselines").toArray())
                if (b.toObject().contains("items"))
                    kept.append(b);
            json["baselines"] = kept;
        });
        QCOMPARE(baselineNames(m), (QStringList{"Baseline", "Kickoff"}));
        QCOMPARE(comparedName(m), QStringLiteral("Baseline"));
        QCOMPARE(finishVariance(m), 0);
    }

    void baselinesALaterBuildsKeysAreKept()
    {
        ChartModel m = baselinesEdited(replanned(), [](QJsonObject &json) {
            QJsonArray list = json.value("baselines").toArray();
            for (int i = 0; i < list.size(); ++i) {
                QJsonObject b = list[i].toObject();
                b["later"] = "kept";
                list[i] = b;
            }
            json["baselines"] = list;
        });
        compareNth(m, 0);
        const QJsonArray saved = FileFormat::chartToJson(m).value("baselines").toArray();
        QCOMPARE(saved.size(), 2);
        for (const QJsonValue &b : saved)
            QCOMPARE(b["later"].toString(), QStringLiteral("kept"));
    }

    void baselinesATemplateHasNone()
    {
        const ChartProject p = Templates::withoutRecord(*FileFormat::projectFromJson(FileFormat::projectToJson(ChartProject::make(replanned()))).project);
        QVERIFY(Baseline::all(p.activeChart()).isEmpty());
        QVERIFY(!FileFormat::chartToJson(p.activeChart()).contains("baselines"));
    }

    // The one compared is MS Project's baseline 0, and the others follow.
    void baselinesMspdiCarriesThemAll()
    {
        const auto read = Interchange::decode(Interchange::encode(replanned(), Interchange::Format::Mspdi), Interchange::Format::Mspdi);
        QVERIFY(read.chart);
        ChartModel m = *read.chart;
        QCOMPARE(baselineNames(m), (QStringList{"Baseline", "Baseline 1"}));
        QCOMPARE(finishVariance(m), 0);
        compareNth(m, 1);
        QCOMPARE(finishVariance(m), 2);
        QCOMPARE(finishVariance(m, "Launch"), 0);
    }

    void baselinesMspdiHoldsElevenAndSkipsInterimPlans()
    {
        ChartModel m = replanned();
        for (int i = 0; i < 12; ++i)
            Baseline::add(m);
        const QByteArray xml = Interchange::encode(m, Interchange::Format::Mspdi);
        auto read = Interchange::decode(xml, Interchange::Format::Mspdi);
        QVERIFY(read.chart);
        QCOMPARE(baselineNames(*read.chart).size(), 11);
        QCOMPARE(baselineNames(*read.chart).last(), QStringLiteral("Baseline 10"));
        QByteArray interim = xml;
        interim.replace("<Number>10</Number>", "<Number>10</Number><Interim>1</Interim>");
        QVERIFY(interim != xml);
        read = Interchange::decode(interim, Interchange::Format::Mspdi);
        QVERIFY(read.chart);
        QCOMPARE(baselineNames(*read.chart).last(), QStringLiteral("Baseline 9"));
    }

    void baselinesCsvCarriesTheOneCompared()
    {
        const auto read = Interchange::decode(Interchange::encode(replanned(), Interchange::Format::Csv), Interchange::Format::Csv);
        QVERIFY(read.chart);
        QCOMPARE(baselineNames(*read.chart), QStringList{"Baseline"});
        QCOMPARE(finishVariance(*read.chart), 0);
    }

    void baselinesTheAssistantIsToldOfThemAll()
    {
        ChartModel m = replanned();
        QVERIFY(AI::ChartSnapshot::encode(m).json.contains(QStringLiteral(
            R"("baselines":[{"name":"Kickoff","set":"2026-09-21"},{"compared":true,"name":"Replan","set":"2026-10-05"}])")));
        // A chart with just the one reads as it always did.
        Baseline::clear(m);
        Baseline::clear(m);
        Baseline::set(m);
        QVERIFY(!AI::ChartSnapshot::encode(m).json.contains(QStringLiteral(R"("baselines")")));
    }

    void baselinesTheAssistantKeepsSeveral()
    {
        ChartModel m = replanned();
        m.items[0].start = kMonday.addDays(5);

        auto r = applyJson(R"({"op":"setBaseline","name":"Rescue plan"})", m);
        QVERIFY(r.report.problems.isEmpty());
        QCOMPARE(baselineNames(r.chart), (QStringList{"Kickoff", "Replan", "Rescue plan"}));
        QCOMPARE(comparedName(r.chart), QStringLiteral("Rescue plan"));
        QVERIFY(r.chart.showsBaseline);

        // One it has is updated, not added again.
        r = applyJson(R"({"op":"setBaseline","name":"kickoff"})", m);
        QCOMPARE(baselineNames(r.chart), (QStringList{"Kickoff", "Replan"}));
        QCOMPARE(comparedName(r.chart), QStringLiteral("Kickoff"));
        QCOMPARE(finishVariance(r.chart), 0);

        r = applyJson(R"({"op":"compareBaseline","name":"Kickoff"})", m);
        QCOMPARE(finishVariance(r.chart), 5);

        r = applyJson(R"({"op":"clearBaseline","name":"Kickoff"})", m);
        QCOMPARE(baselineNames(r.chart), QStringList{"Replan"});

        // Comparing with the one compared only shows it, so there's nothing to do once it's shown.
        QVERIFY(applyJson(R"({"op":"compareBaseline","name":"Replan"})", m).chart.showsBaseline);
        m.showsBaseline = true;
        for (const char *operation : {R"({"op":"compareBaseline","name":"Nope"})", R"({"op":"compareBaseline"})",
                                      R"({"op":"clearBaseline","name":"Nope"})", R"({"op":"clearBaseline","name":"Kickoff","items":["Build"]})",
                                      R"({"op":"compareBaseline","name":"Replan"})"}) {
            r = applyJson(operation, m);
            QVERIFY2(r.report.skipped == 1 && r.report.problems.size() == 1, operation);
        }
    }

    // Themes: what follows a theme and what doesn't, the file format old and new builds read,
    // and the tabs' lock. The Mac's ThemeTests pin the same cases.
    void themesFollowAndKeepCustomColours()
    {
        ChartModel m = themedChart();
        QCOMPARE(m.items[0].color, QColor(0x4A, 0x90, 0xD9));
        QCOMPARE(m.items[1].color, QColor(0xE0, 0x53, 0x3D));
        QVERIFY(m.hasCustomColors());

        m.applyTheme(*ChartTheme::builtIn(QStringLiteral("blueprint")));
        QCOMPARE(m.items[0].color, m.theme.kindColor(ItemKind::Task));
        QCOMPARE(m.items[2].color, QColor(0x12, 0x34, 0x56));

        m.applyTheme(*ChartTheme::builtIn(QStringLiteral("Monochrome")), true);
        QVERIFY(m.items[2].themeColor == ThemeColor::kindDefault());
        QCOMPARE(m.items[2].color, m.theme.kindColor(ItemKind::Task));
        QVERIFY(!m.hasCustomColors());

        // A palette slot follows the theme; opacity stays the item's own.
        m.items[0].opacity = 0.5;
        m.setColor(m.items[0].id, ThemeColor::palette(2));
        QCOMPARE(m.items[0].color, m.theme.palette[2]);
        m.applyTheme(*ChartTheme::builtIn(QStringLiteral("colorBlindSafe")));
        QCOMPARE(m.items[0].color, m.theme.palette[2]);
        QCOMPARE(m.items[0].opacity, 0.5);
    }

    void themesSurviveSavingAndOldFilesOpenInClassic()
    {
        ChartModel m = themedChart();
        m.applyTheme(*ChartTheme::builtIn(QStringLiteral("presentation")));
        m.setColor(m.items[0].id, ThemeColor::palette(4));
        const QJsonObject json = FileFormat::projectToJson(ChartProject::make(m));
        const QJsonObject item = json[QStringLiteral("sheets")].toArray()[0].toObject()[QStringLiteral("chart")]
                                     .toObject()[QStringLiteral("items")].toArray()[0].toObject();
        QCOMPARE(item[QStringLiteral("themeColor")].toString(), QStringLiteral("palette5"));
        QVERIFY(item.contains(QStringLiteral("color")));
        const auto reopened = FileFormat::projectFromJson(json).project;
        QVERIFY(reopened);
        QVERIFY(reopened->activeChart().theme == m.theme);
        QVERIFY(reopened->activeChart().items[0].themeColor == ThemeColor::palette(4));

        // Unknown values fall back to Classic's rather than refusing the chart.
        const ChartTheme future = ChartTheme::fromJson(QJsonDocument::fromJson(
            R"({"baseID":"neon","name":"Neon","barCorners":"hexagonal","milestoneShape":"star","textScale":9})").object());
        QCOMPARE(future.name, QStringLiteral("Neon"));
        QCOMPARE(future.barCorners, BarCorners::Rounded);
        QCOMPARE(future.milestoneShape, MilestoneStyle::Triangle);
        QCOMPARE(future.textScale, 2.0);
        QVERIFY(future.palette == ChartTheme::classic().palette);

        // A file from before themes: the Mac's old blue and the port's own default follow the
        // theme; anything else was chosen.
        QJsonObject old = FileFormat::projectToJson(ChartProject::make(themedChart()));
        QJsonArray sheets = old[QStringLiteral("sheets")].toArray();
        QJsonObject sheet = sheets[0].toObject();
        QJsonObject chart = sheet[QStringLiteral("chart")].toObject();
        chart.remove(QStringLiteral("theme"));
        QJsonArray items = chart[QStringLiteral("items")].toArray();
        const QVector<std::pair<const char *, QColor>> colors{
            {"milestone", QColor(0x00, 0x7A, 0xFF)}, {"summary", QColor(0x3A, 0x3F, 0x4B)}, {"task", QColor::fromRgbF(0.2f, 0.6f, 0.4f)}};
        for (int i = 0; i < items.size(); ++i) {
            QJsonObject o = items[i].toObject();
            o.remove(QStringLiteral("themeColor"));
            o[QStringLiteral("kind")] = QLatin1String(colors[i].first);
            o[QStringLiteral("color")] = QJsonObject{{QStringLiteral("red"), colors[i].second.redF()},
                                                     {QStringLiteral("green"), colors[i].second.greenF()},
                                                     {QStringLiteral("blue"), colors[i].second.blueF()},
                                                     {QStringLiteral("opacity"), 1}};
            items[i] = o;
        }
        chart[QStringLiteral("items")] = items;
        sheet[QStringLiteral("chart")] = chart;
        sheets[0] = sheet;
        old[QStringLiteral("sheets")] = sheets;
        const auto opened = FileFormat::projectFromJson(old).project;
        QVERIFY(opened);
        ChartModel back = opened->activeChart();
        QVERIFY(back.theme == ChartTheme::classic());
        QVERIFY(back.items[0].themeColor == ThemeColor::kindDefault());
        QVERIFY(back.items[1].themeColor == ThemeColor::kindDefault());
        QVERIFY(back.items[2].themeColor == ThemeColor::custom());
        Scheduler::normalize(back);
        QCOMPARE(back.items[0].color, QColor(0xE0, 0x53, 0x3D));
        QVERIFY(!opened->themesLinked);
    }

    void themesWorkOutLabelColours()
    {
        GanttItem callout = GanttItem::make(ItemKind::Callout, kMonday, 0);
        callout.color = QColor(0xFF, 0xF3, 0xB8);
        QCOMPARE(callout.defaultTextColor(ChartTheme::classic()), QColor(0x1E, 0x1E, 0x1E));
        GanttItem task = GanttItem::make(ItemKind::Task, kMonday, 0);
        task.color = QColor(0x0F, 0x2A, 0x4A);
        QCOMPARE(task.defaultTextColor(ChartTheme::classic()), QColor(Qt::white));
        const ChartTheme blueprint = *ChartTheme::builtIn(QStringLiteral("blueprint"));
        const GanttItem milestone = GanttItem::make(ItemKind::Milestone, kMonday, 0);
        QCOMPARE(milestone.defaultTextColor(blueprint), *blueprint.secondaryText);
    }

    // A theme that lightens the part still to do gives a bar two shades, and its label reads
    // against the one beneath it (the Mac's barLabelsReadOnTheShadeBeneathThem).
    void themesColourBarLabelsByShade()
    {
        const QColor white(255, 255, 255), dark(0x1E, 0x1E, 0x1E);
        GanttItem task = GanttItem::make(ItemKind::Task, kMonday, 0);
        for (const QString &name : {QStringLiteral("presentation"), QStringLiteral("monochrome")}) {
            const ChartTheme theme = *ChartTheme::builtIn(name);
            task.color = theme.kindColor(ItemKind::Task);
            task.percentComplete = 0;
            QCOMPARE(task.defaultTextColor(theme).rgb(), dark.rgb());
            QCOMPARE(task.barLabelInk(theme).start().rgb(), dark.rgb());
            QVERIFY(!task.barLabelInk(theme).isSplit());
            task.percentComplete = 0.4;
            QCOMPARE(task.defaultTextColor(theme).rgb(), white.rgb());
            QCOMPARE(task.barLabelInk(theme).done.rgb(), white.rgb());
            QCOMPARE(task.barLabelInk(theme).remaining.rgb(), dark.rgb());
            QCOMPARE(task.barLabelInk(theme).doneShare, 0.4);
            QVERIFY(task.barLabelInk(theme).isSplit());
            task.percentComplete = 1;
            QCOMPARE(task.barLabelInk(theme).start().rgb(), white.rgb());
            QVERIFY(!task.barLabelInk(theme).isSplit());
        }
        // A pale fill's label is near-black all along, a chosen colour is kept, and a theme
        // that darkens the done part has one shade.
        const ChartTheme presentation = *ChartTheme::builtIn(QStringLiteral("presentation"));
        task.percentComplete = 0.4;
        task.color = QColor(0xFE, 0xF3, 0xC7);
        QVERIFY(!task.barLabelInk(presentation).isSplit());
        task.color = QColor(0x2F, 0x6F, 0xDE);
        QVERIFY(!task.barLabelInk(ChartTheme::classic()).isSplit());
        QCOMPARE(task.barLabelInk(ChartTheme::classic()).start().rgb(), white.rgb());
        task.text.textColor = QColor(0xFF, 0xD5, 0x4F);
        QVERIFY(!task.barLabelInk(presentation).isSplit());
        QCOMPARE(task.barLabelInk(presentation).start().rgb(), QColor(0xFF, 0xD5, 0x4F).rgb());
    }

    void themesLockTabsTogether()
    {
        ChartProject p = ChartProject::make(themedChart());
        const QUuid first = p.activeSheetID;
        const QUuid second = p.addSheet();
        const ChartTheme blueprint = *ChartTheme::builtIn(QStringLiteral("blueprint"));
        p.applyTheme(blueprint, false, second);
        QVERIFY(p.sheets[p.indexOf(first)].chart.theme == ChartTheme::classic());
        p.setThemesLinked(true);
        for (const ChartSheet &s : p.sheets)
            QVERIFY(s.chart.theme == blueprint);
        const ChartTheme mono = *ChartTheme::builtIn(QStringLiteral("monochrome"));
        p.applyTheme(mono, false, first);
        for (const ChartSheet &s : p.sheets)
            QVERIFY(s.chart.theme == mono);
        const QUuid third = p.addSheet();
        QVERIFY(p.sheets[p.indexOf(third)].chart.theme == mono);
    }

    void themesGroupingKeepsASharedChosenColour()
    {
        ChartModel m = ChartModel::makeNew(kMonday);
        m.items.clear();
        GanttItem a = GanttItem::make(ItemKind::Task, kMonday, 0), b = GanttItem::make(ItemKind::Task, kMonday.addDays(2), 1);
        m.items = {a, b};
        m.setColor(a.id, ThemeColor::palette(1));
        m.setColor(b.id, ThemeColor::palette(1));
        ChartModel plain = m;
        const QUuid summary = Ops::group(m, {a.id, b.id});
        QVERIFY(m.find(summary)->themeColor == ThemeColor::palette(1));
        plain.items[0].themeColor = plain.items[1].themeColor = ThemeColor::kindDefault();
        const QUuid plainSummary = Ops::group(plain, {a.id, b.id});
        Scheduler::normalize(plain);
        QVERIFY(plain.find(plainSummary)->themeColor == ThemeColor::kindDefault());
        QCOMPARE(plain.find(plainSummary)->color, QColor(0x3A, 0x3F, 0x4B));
    }

    // setTheme picks a built-in theme and adjusts it, items take palette slots or colours of
    // their own, and locked tabs follow. The Mac's theAssistantSetsThemes pins the same case.
    void assistantSetsThemes()
    {
        auto ops = [](const char *json) { return AI::OperationBatch::fromJson(QJsonDocument::fromJson(json).object()).operations; };
        ChartModel m = ChartModel::makeNew(kMonday);
        m.items.clear();
        const QStringList names{QStringLiteral("Plan"), QStringLiteral("Build"), QStringLiteral("Ship")};
        for (int i = 0; i < names.size(); ++i) {
            GanttItem it = GanttItem::make(ItemKind::Task, kMonday, i);
            it.name = names[i];
            m.items.push_back(it);
        }
        ChartProject project = ChartProject::make(m);
        const QUuid front = project.activeSheetID;
        project.addSheet();
        project.activeSheetID = front;
        project.themesLinked = true;
        QHash<QUuid, AI::HandleTable> handles;
        for (const ChartSheet &s : project.sheets)
            handles.insert(s.id, AI::HandleTable(s.chart));

        const auto r = AI::apply(ops(kThemeForSlides), project, front, handles);
        QVERIFY2(r.report.problems.isEmpty(), qPrintable(r.report.problems.join(QStringLiteral("; "))));
        QCOMPARE(r.report.applied, 3);
        const ChartModel &themed = r.project.sheets[r.project.indexOf(front)].chart;
        QCOMPARE(themed.theme.baseID, QStringLiteral("presentation"));
        QVERIFY(themed.theme.isModified);
        QCOMPARE(themed.theme.barCorners, BarCorners::Square);
        QCOMPARE(*themed.theme.pageBackground, QColor(0xFA, 0xFA, 0xF7));
        QVERIFY(themed.items[0].themeColor == ThemeColor::kindDefault());
        QCOMPARE(themed.items[0].color, themed.theme.kindColor(ItemKind::Task));
        QVERIFY(themed.items[1].themeColor == ThemeColor::palette(2));
        QCOMPARE(themed.items[1].color, themed.theme.palette[2]);
        QVERIFY(themed.items[2].themeColor == ThemeColor::custom());
        QCOMPARE(themed.items[2].color, QColor(0x12, 0x34, 0x56));
        for (const ChartSheet &s : r.project.sheets)
            QVERIFY(s.chart.theme == themed.theme);

        const QString snapshot = AI::ChartSnapshot::encode(themed).json;
        QVERIFY(snapshot.contains(QStringLiteral("\"name\":\"Presentation (modified)\"")));
        QVERIFY(snapshot.contains(QStringLiteral("\"color\":\"palette3\"")));

        const auto refused = AI::apply(ops(kThemeRefusals), themed, AI::HandleTable(themed));
        const QString problems = refused.report.problems.join(QStringLiteral("; "));
        QVERIFY2(problems.contains(QStringLiteral("no theme named 'neon'")), qPrintable(problems));
        QVERIFY2(problems.contains(QStringLiteral("barCorners 'hexagonal'")), qPrintable(problems));
        QCOMPARE(refused.chart.theme.barCorners, BarCorners::Square);
        QVERIFY(!refused.chart.theme.linkColor);
    }

    // Colour rules: what each colours items by, how they meet hand-chosen colours, phases'
    // stable colours, the file, the legend, and the tabs' lock. The Mac's ColorRuleTests pin
    // the same cases.
    static GanttItem ruleTask(const QString &name, int row, const QDate &start, int days, double percent = 0)
    {
        GanttItem it = GanttItem::make(ItemKind::Task, start, row);
        it.name = name;
        it.duration = days;
        it.percentComplete = percent;
        return it;
    }

    static const GanttItem &named(const ChartModel &m, const QString &name)
    {
        return *std::find_if(m.items.cbegin(), m.items.cend(), [&](const GanttItem &it) { return it.name == name; });
    }

    void colorRulesJudgeStatusAgainstToday()
    {
        const QDate start = QDate::currentDate().addDays(-10);
        ChartModel m = ChartModel::makeNew(start);
        m.items = {ruleTask(QStringLiteral("Done"), 0, start, 5, 1), ruleTask(QStringLiteral("On track"), 1, start.addDays(8), 4, 0.5),
                   ruleTask(QStringLiteral("Behind"), 2, start.addDays(5), 10, 0.2), ruleTask(QStringLiteral("Later"), 3, start.addDays(12), 3)};
        m.setColorRule(ColorRule{ColorRule::Kind::Status, {}});
        const StatusColors &c = m.theme.statusColors;
        QCOMPARE(named(m, QStringLiteral("Done")).color, c.complete);
        QCOMPARE(named(m, QStringLiteral("On track")).color, c.onTrack);
        QCOMPARE(named(m, QStringLiteral("Behind")).color, c.behind);
        QCOMPARE(named(m, QStringLiteral("Later")).color, c.notStarted);
        GanttItem milestone = GanttItem::make(ItemKind::Milestone, start.addDays(9), 4);
        QCOMPARE(ColorRules::status(m, milestone, start.addDays(10)), ItemStatus::Behind);
        m.setColorRule(std::nullopt);
        QCOMPARE(named(m, QStringLiteral("Behind")).color, ChartTheme::classic().kindColor(ItemKind::Task));
    }

    void colorRulesKeepPhaseColours()
    {
        const QDate start = QDate::currentDate().addDays(-10);
        ChartModel m = ChartModel::makeNew(start);
        GanttItem design = GanttItem::make(ItemKind::Summary, start, 0), build = GanttItem::make(ItemKind::Summary, start, 3);
        design.name = QStringLiteral("Design");
        build.name = QStringLiteral("Build");
        GanttItem sketch = ruleTask(QStringLiteral("Sketch"), 1, start, 3), code = ruleTask(QStringLiteral("Code"), 4, start.addDays(3), 5);
        sketch.parent = design.id;
        code.parent = build.id;
        m.items = {design, build, sketch, code, ruleTask(QStringLiteral("Loose"), 6, start, 2)};
        m.setColorRule(ColorRule{ColorRule::Kind::Phase, {}});
        const QVector<QColor> &palette = m.theme.palette;
        QCOMPARE(named(m, QStringLiteral("Design")).phaseSlot, std::optional<int>(0));
        QCOMPARE(named(m, QStringLiteral("Build")).phaseSlot, std::optional<int>(1));
        QCOMPARE(named(m, QStringLiteral("Sketch")).color, palette[0]);
        QCOMPARE(named(m, QStringLiteral("Code")).color, palette[1]);
        QCOMPARE(named(m, QStringLiteral("Loose")).color, ChartTheme::classic().kindColor(ItemKind::Task));

        GanttItem plan = GanttItem::make(ItemKind::Summary, start, -1);
        plan.name = QStringLiteral("Plan");
        m.items.push_back(plan);
        m.resolveThemeColors();
        QCOMPARE(named(m, QStringLiteral("Plan")).phaseSlot, std::optional<int>(2));
        QCOMPARE(named(m, QStringLiteral("Sketch")).color, palette[0]);

        m.setColor(build.id, ThemeColor::palette(5));
        QVERIFY(named(m, QStringLiteral("Build")).themeColor == ThemeColor::kindDefault());
        QCOMPARE(named(m, QStringLiteral("Code")).color, palette[5]);
        m.setColorRule(std::nullopt);
        QCOMPARE(named(m, QStringLiteral("Code")).color, ChartTheme::classic().kindColor(ItemKind::Task));
        QCOMPARE(named(m, QStringLiteral("Build")).phaseSlot, std::optional<int>(5));
    }

    void colorRulesLeaveChosenColoursUnlessRestyled()
    {
        const QDate start = QDate::currentDate().addDays(-10);
        ChartModel m = ChartModel::makeNew(start);
        GanttItem mine = ruleTask(QStringLiteral("Mine"), 0, start, 5, 1);
        mine.themeColor = ThemeColor::custom();
        mine.color = QColor(0x12, 0x34, 0x56);
        m.items = {mine};
        m.setColorRule(ColorRule{ColorRule::Kind::Status, {}});
        QCOMPARE(m.items[0].color, QColor(0x12, 0x34, 0x56));
        QVERIFY(!ColorRules::isColoredByRule(m, m.items[0]));
        m.setColorRule(ColorRule{ColorRule::Kind::Status, {}}, true);
        QCOMPARE(m.items[0].color, m.theme.statusColors.complete);
        QVERIFY(ColorRules::isColoredByRule(m, m.items[0]));
    }

    void colorRulesByResourceCriticalAndMarker()
    {
        const QDate start = QDate::currentDate().addDays(-10);
        ChartModel m = ChartModel::makeNew(start);
        GanttItem first = ruleTask(QStringLiteral("First"), 0, start, 5), second = ruleTask(QStringLiteral("Second"), 1, start.addDays(5), 5),
                  aside = ruleTask(QStringLiteral("Aside"), 2, start, 2);
        m.items = {first, second, aside};
        m.dependencies = {Dependency{QUuid::createUuid(), first.id, second.id, DependencyType::FinishToStart}};
        const QUuid alice = m.addResource(QStringLiteral("Alice"));
        m.allocate(alice, first.id);

        m.setColorRule(ColorRule{ColorRule::Kind::Resource, {}});
        QCOMPARE(named(m, QStringLiteral("First")).color, m.resources[0].color);
        QCOMPARE(named(m, QStringLiteral("Second")).color, ChartTheme::classic().kindColor(ItemKind::Task));

        m.setColorRule(ColorRule{ColorRule::Kind::CriticalPath, {}});
        QCOMPARE(named(m, QStringLiteral("Second")).color, CriticalPathAnalysis::highlightColor());
        QCOMPARE(named(m, QStringLiteral("Aside")).color,
                 Themes::mixed(ChartTheme::classic().kindColor(ItemKind::Task), Qt::white, ColorRules::kMutedShare));

        const QUuid risk = m.addMarker(MarkerKind::Level, QStringLiteral("Risk"));
        m.setMarker(risk, {first.id}, 2);
        m.setMarker(risk, {second.id}, 0);
        m.setColorRule(ColorRule{ColorRule::Kind::Marker, risk});
        const MarkerDefinition &d = *m.findMarker(risk);
        QCOMPARE(named(m, QStringLiteral("First")).color, Themes::mixed(d.color, Qt::white, ColorRules::markerShare(1)));
        QCOMPARE(named(m, QStringLiteral("Second")).color, Themes::mixed(d.color, Qt::white, ColorRules::markerShare(0)));
        QCOMPARE(named(m, QStringLiteral("Aside")).color, ChartTheme::classic().kindColor(ItemKind::Task));
    }

    void colorRulesSurviveSavingAndLockTabs()
    {
        const QDate start = QDate::currentDate().addDays(-10);
        ChartModel m = ChartModel::makeNew(start);
        m.items.clear();
        GanttItem phase = GanttItem::make(ItemKind::Summary, start, 0);
        m.items = {phase};
        m.setColorRule(ColorRule{ColorRule::Kind::Phase, {}});
        const auto reopened = FileFormat::projectFromJson(FileFormat::projectToJson(ChartProject::make(m))).project;
        QVERIFY(reopened);
        QVERIFY((reopened->activeChart().colorRule == ColorRule{ColorRule::Kind::Phase, {}}));
        QCOMPARE(reopened->activeChart().items[0].phaseSlot, std::optional<int>(0));
        QVERIFY(!ColorRule::fromJson(QJsonObject{{QStringLiteral("kind"), QStringLiteral("weather")}}));

        // The legend explains status; phase needs no line.
        ChartModel s = ChartModel::makeNew(start);
        s.setColorRule(ColorRule{ColorRule::Kind::Status, {}});
        const auto legend = ColorRules::legend(s);
        QVERIFY(legend);
        QCOMPARE(legend->entries.size(), 4);
        QCOMPARE(legend->entries[2].label, QStringLiteral("Behind"));
        s.setColorRule(ColorRule{ColorRule::Kind::Phase, {}});
        QVERIFY(!ColorRules::legend(s));

        ChartProject p = ChartProject::make(ChartModel::makeNew(start));
        const QUuid first = p.activeSheetID;
        p.addSheet();
        p.setThemesLinked(true);
        p.setColorRule(ColorRule{ColorRule::Kind::Status, {}}, false, first);
        for (const ChartSheet &sheet : p.sheets)
            QVERIFY((sheet.chart.colorRule == ColorRule{ColorRule::Kind::Status, {}}));
    }

    // setColorRule sets a rule, reaches locked tabs, and refuses what it can't name. The Mac's
    // theAssistantSetsColorRules pins the same case.
    void assistantSetsColorRules()
    {
        auto ops = [](const char *json) { return AI::OperationBatch::fromJson(QJsonDocument::fromJson(json).object()).operations; };
        ChartModel m = ChartModel::makeNew(kMonday);
        m.items.clear();
        GanttItem mine = GanttItem::make(ItemKind::Task, kMonday, 0);
        mine.name = QStringLiteral("Mine");
        mine.themeColor = ThemeColor::custom();
        mine.color = QColor(0x12, 0x34, 0x56);
        m.items = {mine, GanttItem::make(ItemKind::Task, kMonday, 1)};
        ChartProject project = ChartProject::make(m);
        const QUuid front = project.activeSheetID;
        project.addSheet();
        project.activeSheetID = front;
        project.themesLinked = true;
        QHash<QUuid, AI::HandleTable> handles;
        for (const ChartSheet &s : project.sheets)
            handles.insert(s.id, AI::HandleTable(s.chart));

        const auto r = AI::apply(ops(kColorByStatus), project, front, handles);
        QVERIFY2(r.report.problems.isEmpty(), qPrintable(r.report.problems.join(QStringLiteral("; "))));
        QCOMPARE(r.report.applied, 1);
        for (const ChartSheet &s : r.project.sheets)
            QVERIFY((s.chart.colorRule == ColorRule{ColorRule::Kind::Status, {}}));
        const ChartModel &coloured = r.project.sheets[r.project.indexOf(front)].chart;
        QCOMPARE(coloured.items[0].color, QColor(0x12, 0x34, 0x56));
        QVERIFY(AI::ChartSnapshot::encode(coloured).json.contains(QStringLiteral("\"colorRule\":\"status\"")));

        ChartModel marked = coloured;
        const QUuid risk = marked.addMarker(MarkerKind::Level, QStringLiteral("Risk"));
        const auto refused = AI::apply(ops(kColorRuleRefusals), marked, AI::HandleTable(marked));
        const QString problems = refused.report.problems.join(QStringLiteral("; "));
        QVERIFY2(problems.contains(QStringLiteral("no rule 'weather'")), qPrintable(problems));
        QVERIFY2(problems.contains(QStringLiteral("Nope")), qPrintable(problems));
        QCOMPARE(refused.report.applied, 1);
        QVERIFY((refused.chart.colorRule == ColorRule{ColorRule::Kind::Marker, risk}));
        QVERIFY(refused.chart.items[0].themeColor == ThemeColor::kindDefault());
    }

    // Copy Style and Paste Style: what travels, what stays, and what each kind takes. The
    // Mac's ObjectStyleTests pin the same cases.
    void objectStyleCarriesLookNotContent()
    {
        ChartModel m = ChartModel::makeNew(kMonday);
        m.items.clear();
        GanttItem source = GanttItem::make(ItemKind::Task, kMonday.addDays(2), 0);
        source.themeColor = ThemeColor::custom();
        source.color = QColor(0x12, 0x34, 0x56);
        source.opacity = 0.5;
        source.text.fontFamily = QStringLiteral("Georgia");
        source.text.pointSize = 15;
        source.text.italic = true;
        source.text.textColor = QColor(0xFF, 0xEE, 0x00);
        source.text.lineSpacing = 1.4;
        source.sizeScale = 1.3;
        GanttItem milestone = GanttItem::make(ItemKind::Milestone, kMonday.addDays(9), 1);
        GanttItem box = GanttItem::make(ItemKind::TextBox, kMonday, 2);
        box.heightRows = 2;
        m.items = {source, milestone, box};
        const ObjectStyle style = ObjectStyle::of(source);
        QVERIFY(Styles::paste(m, style, {milestone.id, box.id}));

        const GanttItem &pm = *m.find(milestone.id);
        QVERIFY(pm.themeColor == ThemeColor::custom());
        QCOMPARE(pm.color, QColor(0x12, 0x34, 0x56));
        QCOMPARE(pm.opacity, 0.5);
        QCOMPARE(pm.text.fontFamily, std::optional<QString>(QStringLiteral("Georgia")));
        QVERIFY(pm.text.italic);
        QCOMPARE(pm.sizeScale, 1.3);
        QCOMPARE(pm.start, kMonday.addDays(9));
        const GanttItem &pb = *m.find(box.id);
        QCOMPARE(pb.sizeScale, 1.0);
        QCOMPARE(pb.heightRows, 2.0);
        QCOMPARE(pb.text.lineSpacing, std::optional<double>(1.4));
        QVERIFY(!Styles::paste(m, style, {milestone.id, box.id}));

        // A palette colour pastes as the slot, so it takes the destination's theme.
        GanttItem slotted = GanttItem::make(ItemKind::Task, kMonday, 3);
        slotted.themeColor = ThemeColor::palette(2);
        ChartModel other = ChartModel::makeNew(kMonday);
        other.items.clear();
        other.applyTheme(*ChartTheme::builtIn(QStringLiteral("blueprint")));
        GanttItem target = GanttItem::make(ItemKind::Task, kMonday, 0);
        other.items = {target};
        Styles::paste(other, ObjectStyle::of(slotted), {target.id});
        QVERIFY(other.items[0].themeColor == ThemeColor::palette(2));
        QCOMPARE(other.items[0].color, other.theme.palette[2]);

        // A callout's alignment goes only to a shape that has one.
        GanttItem callout = GanttItem::make(ItemKind::Callout, kMonday, 4);
        callout.text.hAlign = HAlign::Left;
        GanttItem task = GanttItem::make(ItemKind::Task, kMonday, 5), box2 = GanttItem::make(ItemKind::TextBox, kMonday, 6);
        ObjectStyle::of(callout).applyTo(task);
        ObjectStyle::of(callout).applyTo(box2);
        QVERIFY(!task.text.hAlign);
        QCOMPARE(box2.text.hAlign, std::optional<HAlign>(HAlign::Left));
    }

    // Layout tidying: Distribute, Sort Rows by Start Date, and Remove Empty Rows. The Mac's
    // LayoutTests pin the same cases.
    // Smart guides: a move snaps to the grid step that lines it up with a still object, when
    // one is in reach, and draws a line along each alignment. The Mac's SmartGuidesTests pins
    // the same cases. A 10-day box at the page's left, a row high, and a target to line up with.
    void smartGuidesSnapToAnAlignmentInReach()
    {
        const QRectF box(0, 0, 30, 20), target(60, 100, 30, 20);
        // Zoomed out, where a day is 3 points, the pointer at day 19 is pulled to day 20.
        auto s = SmartGuides::snap(box, QSizeF(57, 0), QSizeF(3, 20), {target}, {target});
        QCOMPARE(s.days, 20);
        QCOMPARE(s.rows, 0);
        // Out of reach, the nearest day wins.
        QCOMPARE(SmartGuides::snap(box, QSizeF(45, 0), QSizeF(3, 20), {target}, {target}).days, 15);
    }

    void smartGuidesNeverSnapOffTheGrid()
    {
        const QRectF box(0, 0, 30, 20), target(60, 100, 30, 20);
        QCOMPARE(SmartGuides::snap(box, QSizeF(57, 0), QSizeF(40, 20), {target}, {target}).days, 1);
        QVERIFY(SmartGuides::lines(box.translated(40, 0), 20, {target}, {target}).isEmpty());
    }

    void smartGuidesDrawALinePerAlignment()
    {
        const QRectF box(0, 0, 30, 20), target(60, 100, 30, 20);
        const auto lines = SmartGuides::lines(box.translated(60, 0), 20, {target}, {target});
        QCOMPARE(lines.size(), 3);
        const double positions[] = {60, 75, 90};
        for (int i = 0; i < 3; ++i)
            QVERIFY(lines[i] == (SmartGuides::Line{true, positions[i], 0, 120}));
    }

    void smartGuidesAlignDownThePageOnlyPastARow()
    {
        const QRectF neighbour(100, 40, 30, 20);
        QVERIFY(SmartGuides::lines(QRectF(0, 40, 20, 20), 20, {}, {neighbour}).isEmpty());
        const auto lines = SmartGuides::lines(QRectF(0, 0, 20, 60), 20, {}, {neighbour});
        QCOMPARE(lines.size(), 1);
        QVERIFY(lines[0] == (SmartGuides::Line{false, 60, 0, 130}));
    }

    // Resizing (v0.64): one edge snaps to a target's feature within reach, otherwise to the
    // nearest step, and the guide runs through it. The Mac's resize guide tests pin the same.
    void smartGuidesSnapAResizedEdge()
    {
        const QRectF target(140, 0, 20, 20);
        QCOMPARE(SmartGuides::snapEdge(100, 37, 10, {target}, true, 44), 4);
        QCOMPARE(SmartGuides::snapEdge(100, 20, 10, {target}, true, 44), 2);
        QCOMPARE(SmartGuides::snapEdge(100, 33, 10, {QRectF(133, 0, 20, 20)}, true, 44), 3);
        const auto lines = SmartGuides::edgeLines(140, true, QRectF(60, 30, 80, 20), {target}, 44);
        QCOMPARE(lines.size(), 1);
        QCOMPARE(lines.first(), (SmartGuides::Line{true, 140, 0, 50}));
        QVERIFY(SmartGuides::edgeLines(150, true, QRectF(60, 30, 90, 20), {target}, 44).isEmpty() == false); // centre
        QVERIFY(SmartGuides::edgeLines(145, true, QRectF(60, 30, 85, 20), {target}, 44).isEmpty());
        // Down the page, only a target taller than a row counts.
        QCOMPARE(SmartGuides::snapEdge(100, 37, 10, {QRectF(0, 140, 20, 20)}, false, 44), 4); // rounds 3.7
        QCOMPARE(SmartGuides::snapEdge(100, 37, 10, {QRectF(0, 140, 20, 100)}, false, 44), 4);
        QCOMPARE(SmartGuides::snapEdge(100, 33, 10, {QRectF(0, 90, 20, 100)}, false, 44), 3);
    }

    void smartGuidesLockedAxesStayPut()
    {
        const QRectF box(0, 0, 30, 20), target(60, 100, 30, 20);
        const auto s = SmartGuides::snap(box, QSizeF(57, 45), QSizeF(3, 20), {target}, {target}, true, true);
        QCOMPARE(s.days, 0);
        QCOMPARE(s.rows, 0);
    }

    void layoutDistributesEvenly()
    {
        ChartModel m = ChartModel::makeNew(kMonday);
        m.items.clear();
        const int starts[] = {0, 2, 3, 10}, rows[] = {0, 1, 5, 9};
        for (int i = 0; i < 4; ++i)
            m.items.push_back(ruleTask(QString(QChar('A' + i)), rows[i], kMonday.addDays(starts[i]), 2));
        QSet<QUuid> ids;
        for (const GanttItem &it : m.items)
            ids.insert(it.id);
        QVERIFY(Ops::distributeHorizontally(m, ids));
        QCOMPARE(kMonday.daysTo(m.items[1].start), 3);
        QCOMPARE(kMonday.daysTo(m.items[2].start), 7);
        QVERIFY(Ops::distributeVertically(m, ids));
        QCOMPARE(m.items[1].row, 3);
        QCOMPARE(m.items[2].row, 6);
        QVERIFY(!Ops::distributeHorizontally(m, {m.items[0].id, m.items[1].id}));
    }

    void layoutSortsRowsIntoAWaterfall()
    {
        ChartModel m = ChartModel::makeNew(kMonday);
        m.items.clear();
        GanttItem phase = GanttItem::make(ItemKind::Summary, kMonday, 0);
        phase.name = QStringLiteral("Phase");
        GanttItem late = ruleTask(QStringLiteral("Late"), 1, kMonday.addDays(8), 2), early = ruleTask(QStringLiteral("Early"), 2, kMonday.addDays(1), 2);
        late.parent = early.parent = phase.id;
        GanttItem note = GanttItem::make(ItemKind::Text, kMonday, 3);
        note.name = QStringLiteral("Note");
        GanttItem aside = GanttItem::make(ItemKind::Text, kMonday.addDays(11), 1);
        aside.name = QStringLiteral("Aside");
        m.items = {phase, late, early, note, ruleTask(QStringLiteral("First"), 4, kMonday, 2), aside};
        Scheduler::rollupSummaries(m);
        QVERIFY(Ops::sortRowsByStart(m));
        QCOMPARE(named(m, QStringLiteral("First")).row, 0);
        QCOMPARE(named(m, QStringLiteral("Phase")).row, 1);
        QCOMPARE(named(m, QStringLiteral("Early")).row, 2);
        QCOMPARE(named(m, QStringLiteral("Late")).row, 4);
        QCOMPARE(named(m, QStringLiteral("Note")).row, 3);
        QCOMPARE(named(m, QStringLiteral("Aside")).row, 4);
        QVERIFY(!Ops::sortRowsByStart(m));
    }

    void layoutRemovesEmptyRows()
    {
        ChartModel m = ChartModel::makeNew(kMonday);
        m.items.clear();
        GanttItem box = GanttItem::make(ItemKind::TextBox, kMonday, 8);
        box.name = QStringLiteral("Box");
        box.heightRows = 4;
        GanttItem now = GanttItem::make(ItemKind::TimeBar, kMonday.addDays(3), 20);
        now.name = QStringLiteral("Now");
        m.items = {ruleTask(QStringLiteral("A"), 2, kMonday, 2), ruleTask(QStringLiteral("B"), 4, kMonday, 2), box, now};
        QVERIFY(Ops::removeEmptyRows(m));
        QCOMPARE(named(m, QStringLiteral("A")).row, 0);
        QCOMPARE(named(m, QStringLiteral("B")).row, 1);
        QCOMPARE(named(m, QStringLiteral("Box")).row, 3);
        QCOMPARE(named(m, QStringLiteral("Now")).row, 20);
        QVERIFY(!Ops::removeEmptyRows(m));
    }

    // Anchoring: annotations glued to schedule items, as on the Mac. The retrofit sample's
    // callouts are anchored on the Mac, and sit at their anchor plus their offset.
    void anchorsPlaceTheSamplesCallouts()
    {
        const auto r = FileFormat::load(sample());
        QVERIFY(r.project);
        // The timeline band measures text, which needs fonts these GUI-less tests don't have.
        ChartModel m = r.project->activeChart();
        m.showsTimeline = false;
        const ChartMetrics cm = ChartMetrics::forModel(m);
        int anchored = 0;
        for (const GanttItem &it : m.items) {
            if (it.anchorItem.isNull())
                continue;
            const GanttItem *anchor = m.find(it.anchorItem);
            QVERIFY(anchor);
            QCOMPARE(Geometry::frame(it, cm).topLeft(), Geometry::frame(*anchor, cm).topLeft() + it.anchorOffset);
            ++anchored;
        }
        QVERIFY(anchored > 0);
        // Saved and reopened, the anchors survive.
        const auto reopened = FileFormat::projectFromJson(FileFormat::projectToJson(*r.project)).project;
        QVERIFY(reopened);
        for (const GanttItem &it : m.items)
            if (!it.anchorItem.isNull()) {
                QCOMPARE(reopened->activeChart().find(it.id)->anchorItem, it.anchorItem);
                QCOMPARE(reopened->activeChart().find(it.id)->anchorOffset, it.anchorOffset);
            }
    }

    // A note glues to the task it's dropped beside, follows it, keeps a move made to it,
    // stays with it at any zoom, and comes free when dragged well away.
    void anchorsGlueFollowAndComeFree()
    {
        ChartModel m = ChartModel::makeNew(kMonday);
        m.items.clear();
        GanttItem build = ruleTask(QStringLiteral("Build"), 2, kMonday.addDays(2), 5);
        GanttItem note = GanttItem::make(ItemKind::Text, kMonday.addDays(8), 2);
        note.name = QStringLiteral("Note");
        m.items = {build, note};
        Anchors::reevaluate(m, {note.id});
        QCOMPARE(m.find(note.id)->anchorItem, build.id);

        auto frameOf = [](const ChartModel &c, const QUuid &id) { return Geometry::frame(*c.find(id), ChartMetrics::forModel(c)); };
        const QPointF gap = frameOf(m, note.id).topLeft() - frameOf(m, build.id).topLeft();

        // The task moves three days later and a row down; the note goes with it.
        ChartModel moved = m;
        moved.find(build.id)->start = build.start.addDays(3);
        moved.find(build.id)->row = 3;
        Anchors::settle(moved, m);
        QCOMPARE(frameOf(moved, note.id).topLeft() - frameOf(moved, build.id).topLeft(), gap);
        QCOMPARE(moved.find(note.id)->row, 3);

        // The note itself moves a day later: it keeps the move, still glued.
        ChartModel nudged = moved;
        nudged.find(note.id)->start = nudged.find(note.id)->start.addDays(1);
        Anchors::settle(nudged, moved);
        const double day = ChartMetrics::forModel(nudged).dayWidth;
        QCOMPARE(frameOf(nudged, note.id).x() - frameOf(moved, note.id).x(), day);
        QCOMPARE(nudged.find(note.id)->anchorItem, build.id);

        // At another zoom the gap in points is unchanged.
        ChartModel zoomed = nudged;
        zoomed.zoom = 2;
        QCOMPARE(frameOf(zoomed, note.id).topLeft() - frameOf(zoomed, build.id).topLeft(),
                 frameOf(nudged, note.id).topLeft() - frameOf(nudged, build.id).topLeft());

        // Within the keep distance it stays glued; dragged far off, it comes free.
        ChartModel near = nudged;
        near.find(note.id)->anchorOffset += QPointF(100, 0);
        Anchors::reevaluate(near, {note.id});
        QCOMPARE(near.find(note.id)->anchorItem, build.id);
        ChartModel far = nudged;
        far.find(note.id)->anchorOffset += QPointF(600, 0);
        Anchors::reevaluate(far, {note.id});
        QVERIFY(far.find(note.id)->anchorItem.isNull());

        // Copied with its task, the copy is glued to the task's copy; copied alone, it's free.
        ChartModel pasted = nudged;
        const QList<QUuid> both = Ops::pasteSubset(pasted, Ops::copySubset(nudged, {build.id, note.id}), 0, 5);
        const GanttItem *noteCopy = nullptr;
        for (const QUuid &id : both)
            if (pasted.find(id)->kind == ItemKind::Text)
                noteCopy = pasted.find(id);
        QVERIFY(noteCopy && both.contains(noteCopy->anchorItem));
        ChartModel alone = nudged;
        const QList<QUuid> single = Ops::pasteSubset(alone, Ops::copySubset(nudged, {note.id}), 0, 5);
        QVERIFY(alone.find(single.first())->anchorItem.isNull());
    }

    // An arrow's line weight: read and written under the Mac's key, carried by Copy Style from
    // one arrow to another, and not onto other kinds.
    void arrowLineWeightTravels()
    {
        ChartModel m = ChartModel::makeNew(kMonday);
        m.items.clear();
        GanttItem arrow = GanttItem::make(ItemKind::Arrow, kMonday, 0);
        arrow.lineWeight = 5;
        GanttItem other = GanttItem::make(ItemKind::Arrow, kMonday, 1);
        GanttItem task = ruleTask(QStringLiteral("T"), 2, kMonday, 3);
        m.items = {arrow, other, task};
        const QJsonObject json = FileFormat::projectToJson(ChartProject::make(m));
        const QJsonObject saved = json[QStringLiteral("sheets")].toArray()[0].toObject()[QStringLiteral("chart")]
                                      .toObject()[QStringLiteral("items")].toArray()[0].toObject();
        QCOMPARE(saved[QStringLiteral("lineWeight")].toDouble(), 5.0);
        const auto reopened = FileFormat::projectFromJson(json).project;
        QVERIFY(reopened);
        QCOMPARE(reopened->activeChart().find(arrow.id)->lineWeight, 5.0);

        Styles::paste(m, ObjectStyle::of(arrow), {other.id, task.id});
        QCOMPARE(m.find(other.id)->lineWeight, 5.0);
        QCOMPARE(m.find(task.id)->lineWeight, 2.0);
    }

    // Markers go out and come back through both formats: names, kinds, and levels, and each
    // value's level and note, as the person's (neither format says who set a value). The
    // Mac's markersTravelThroughInterchange pins the same case.
    void markersTravelThroughInterchange_data()
    {
        QTest::addColumn<int>("format");
        QTest::newRow("csv") << int(Interchange::Format::Csv);
        QTest::newRow("mspdi") << int(Interchange::Format::Mspdi);
    }

    void markersTravelThroughInterchange()
    {
        QFETCH(int, format);
        const auto f = Interchange::Format(format);
        ChartModel m = ChartModel::makeNew(kMonday);
        m.items.clear();
        GanttItem task = GanttItem::make(ItemKind::Task, kMonday, 0);
        task.name = QStringLiteral("Build");
        task.duration = 5;
        GanttItem milestone = GanttItem::make(ItemKind::Milestone, kMonday.addDays(7), 1);
        milestone.name = QStringLiteral("Launch");
        m.items = {task, milestone};
        const QUuid risk = m.addMarker(MarkerKind::Level, QStringLiteral("Risk"));
        const QUuid test = m.addMarker(MarkerKind::Flag, QStringLiteral("Extra test required"));
        m.setMarker(risk, {task.id}, 2, QStringLiteral("Rewrites the ledger"), MarkerSetter::Assistant);
        m.setMarker(risk, {milestone.id}, 0);
        m.setMarker(test, {task.id});

        const auto result = Interchange::decode(Interchange::encode(m, f), f);
        QVERIFY2(result.chart, qPrintable(result.error));
        const ChartModel &back = *result.chart;
        QCOMPARE(back.markers.size(), 2);
        QCOMPARE(back.markers[0].name, QStringLiteral("Risk"));
        QCOMPARE(back.markers[0].kind, MarkerKind::Level);
        QCOMPARE(back.markers[0].levels, Markers::kDefaultLevels);
        QCOMPARE(back.markers[1].name, QStringLiteral("Extra test required"));
        QCOMPARE(back.markers[1].kind, MarkerKind::Flag);
        auto named = [&](const QString &name) {
            return *std::find_if(back.items.cbegin(), back.items.cend(), [&](const GanttItem &it) { return it.name == name; });
        };
        const auto build = back.appliedMarkers(named(QStringLiteral("Build")));
        QCOMPARE(build.size(), 2);
        QCOMPARE(build[0].definition.describe(build[0].value), QStringLiteral("Risk: High"));
        QCOMPARE(build[1].definition.describe(build[1].value), QStringLiteral("Extra test required"));
        QCOMPARE(build[0].value.note, QStringLiteral("Rewrites the ledger"));
        QVERIFY(std::all_of(build.cbegin(), build.cend(), [](const AppliedMarker &a) { return a.value.setBy == MarkerSetter::Person; }));
        const auto launch = back.appliedMarkers(named(QStringLiteral("Launch")));
        QCOMPARE(launch.size(), 1);
        QCOMPARE(launch[0].value.level, std::optional<int>(0));
    }

    // A spreadsheet's own extra columns aren't markers; only "Marker:" ones are.
    void onlyMarkerColumnsBecomeMarkers()
    {
        const QByteArray csv = "ID,Name,Start,Finish,Cost,Marker: Risk (Low / High),Marker note: Risk,Marker: Blocked\n"
                               "1,Build,2026-09-21,2026-09-25,4000,High,No tests,yes\n"
                               "2,Test,2026-09-28,2026-10-02,1000,,,no\n";
        const auto result = Interchange::decode(csv, Interchange::Format::Csv);
        QVERIFY2(result.chart, qPrintable(result.error));
        const ChartModel &m = *result.chart;
        QCOMPARE(m.markers.size(), 2);
        QCOMPARE(m.markers[0].name, QStringLiteral("Risk"));
        QCOMPARE(m.markers[1].name, QStringLiteral("Blocked"));
        const auto build = m.appliedMarkers(m.items[0]);
        QCOMPARE(build.size(), 2);
        QCOMPARE(build[0].definition.describe(build[0].value), QStringLiteral("Risk: High"));
        QCOMPARE(build[1].definition.describe(build[1].value), QStringLiteral("Blocked"));
        QCOMPARE(build[0].value.note, QStringLiteral("No tests"));
        QVERIFY(m.appliedMarkers(m.items[1]).isEmpty());
    }

    // Markers: saved and reopened, only on schedule items, levels clamped, and a note and
    // who set it kept through an edit. The Mac's MarkerTests pin the same cases.
    void markersModelAndFile()
    {
        ChartModel m = ChartModel::makeNew(kMonday);
        m.items.clear();
        GanttItem task = GanttItem::make(ItemKind::Task, kMonday, 0);
        task.name = QStringLiteral("Build");
        GanttItem text = GanttItem::make(ItemKind::Text, kMonday, 1);
        m.items = {task, text};
        const QUuid risk = m.addMarker(MarkerKind::Level, QStringLiteral("Risk"));
        QVERIFY(m.setMarker(risk, {task.id, text.id}, 9));
        QCOMPARE(m.find(task.id)->markers.first().level, std::optional<int>(2));
        QVERIFY(m.find(text.id)->markers.isEmpty());

        m.setMarker(risk, {task.id}, 2, QStringLiteral("Touches the ledger"), MarkerSetter::Assistant);
        m.setMarker(risk, {task.id}, 1, std::nullopt, MarkerSetter::Person);
        QCOMPARE(m.find(task.id)->markers.first().note, QStringLiteral("Touches the ledger"));
        QCOMPARE(m.find(task.id)->markers.first().setBy, MarkerSetter::Person);

        MarkerDefinition shrunk = *m.findMarker(risk);
        shrunk.levels = {QStringLiteral("Low"), QStringLiteral("High")};
        shrunk.glyph = MarkerGlyph::Warning;
        m.updateMarker(shrunk);
        QCOMPARE(m.find(task.id)->markers.first().level, std::optional<int>(1));

        m.showsMarkers = false;
        ChartProject project = ChartProject::make(m);
        const auto reopened = FileFormat::projectFromJson(FileFormat::projectToJson(project)).project;
        QVERIFY(reopened);
        const ChartModel &back = reopened->activeChart();
        QVERIFY(back.markers == m.markers);
        QVERIFY(back.find(task.id)->markers == m.find(task.id)->markers);
        QVERIFY(!back.showsMarkers);

        // A later build's glyph and kind fall back rather than refusing the file.
        QJsonObject json = FileFormat::projectToJson(project);
        const QString text2 = QString::fromUtf8(QJsonDocument(json).toJson()).replace(QStringLiteral("\"warning\""), QStringLiteral("\"rocket\""));
        const auto future = FileFormat::projectFromJson(QJsonDocument::fromJson(text2.toUtf8()).object()).project;
        QVERIFY(future);
        QCOMPARE(future->activeChart().markers.first().glyph, MarkerGlyph::Flag);

        m.removeMarker(risk);
        QVERIFY(m.markers.isEmpty() && m.find(task.id)->markers.isEmpty());
    }

    // The assistant's markers: the Mac's setsMarkersAndKeepsItsRules, on the same fixtures.
    void assistantSetsMarkersAndKeepsItsRules()
    {
        ChartModel m = ChartModel::makeNew(kMonday);
        m.items.clear();
        const QStringList names{QStringLiteral("Plan"), QStringLiteral("Spec"), QStringLiteral("Wire"),
                                QStringLiteral("Payments rewrite"), QStringLiteral("Settings screen")};
        for (int i = 0; i < names.size(); ++i) {
            GanttItem it = GanttItem::make(ItemKind::Task, kMonday, i);
            it.name = names[i];
            m.items.push_back(it);
        }
        auto ops = [](const char *json) { return AI::OperationBatch::fromJson(QJsonDocument::fromJson(json).object()).operations; };
        auto byName = [](const ChartModel &c, const QString &n) {
            for (const GanttItem &it : c.items)
                if (it.name == n)
                    return it;
            return GanttItem();
        };

        auto r = AI::apply(ops(kMarkersRateRisk), m, AI::HandleTable(m));
        QVERIFY2(r.report.problems.isEmpty(), qPrintable(r.report.problems.join(QStringLiteral("; "))));
        QCOMPARE(r.report.applied, 3);
        m = r.chart;
        QCOMPARE(m.markers.size(), 1);
        const MarkerDefinition risk = m.markers.first();
        QCOMPARE(risk.name, QStringLiteral("Risk"));
        QCOMPARE(risk.glyph, MarkerGlyph::Warning);
        const QVector<AppliedMarker> rewrite = m.appliedMarkers(byName(m, QStringLiteral("Payments rewrite")));
        QCOMPARE(risk.describe(rewrite.first().value), QStringLiteral("Risk: High"));
        QCOMPARE(rewrite.first().value.setBy, MarkerSetter::Assistant);
        QVERIFY(rewrite.first().value.note.contains(QStringLiteral("LedgerPosting")));

        const QString snapshot = AI::ChartSnapshot::encode(m).json;
        QVERIFY(snapshot.contains(QStringLiteral("\"h\":\"%1\"")));
        QVERIFY(snapshot.contains(QStringLiteral("\"by\":\"assistant\"")));

        m.setMarker(risk.id, {byName(m, QStringLiteral("Settings screen")).id}, 1, std::nullopt, MarkerSetter::Person);
        r = AI::apply(ops(kMarkersRefusals), m, AI::HandleTable(m));
        const QString problems = r.report.problems.join(QStringLiteral("; "));
        QVERIFY2(problems.contains(QStringLiteral("note saying why is required")), qPrintable(problems));
        QVERIFY2(problems.contains(QStringLiteral("the person set Risk: Medium")), qPrintable(problems));
        QCOMPARE(r.chart.markers.size(), 1);
        QCOMPARE(r.chart.appliedMarkers(byName(r.chart, QStringLiteral("Settings screen"))).first().value.setBy, MarkerSetter::Person);

        r = AI::apply(ops(kMarkersOverride), m, AI::HandleTable(m));
        const MarkerValue overridden = r.chart.appliedMarkers(byName(r.chart, QStringLiteral("Settings screen"))).first().value;
        QCOMPARE(overridden.level, std::optional<int>(2));
        QCOMPARE(overridden.setBy, MarkerSetter::Assistant);
    }

    // The schema is JSON in a string, so a stray escape would break it silently.
    void operationsSchemaParsesAndCoversEveryOperation()
    {
        const QJsonObject schema = PromptBuilder::operationsSchemaObject();
        const QJsonArray ops = schema[QStringLiteral("properties")][QStringLiteral("operations")][QStringLiteral("items")]
                                   [QStringLiteral("properties")][QStringLiteral("op")][QStringLiteral("enum")].toArray();
        QVERIFY(!ops.isEmpty());
        for (const QJsonValue &op : ops)
            QVERIFY2(AI::operationKind(op.toString()), qPrintable(op.toString()));
        QVERIFY(ops.contains(QStringLiteral("setMarker")));
    }

    // The Mac system prompt's worked examples, applied as the model would send them.
    void assistantAppliesThePromptsExamples()
    {
        ChartModel m = ChartModel::makeNew(kMonday);
        auto batch = [](const char *json) { return AI::OperationBatch::fromJson(QJsonDocument::fromJson(json).object()); };

        // Example 1: a fresh plan, linked by keys minted in the same batch.
        auto r = AI::apply(batch(kAssistantFixture0).operations, m, AI::HandleTable(m));
        QCOMPARE(r.report.applied, 5);
        QVERIFY(r.report.problems.isEmpty());
        m = r.chart;
        QCOMPARE(m.items.size(), 3);
        QCOMPARE(m.items[0].duration, 21);
        QCOMPARE(m.items[1].start, kMonday.addDays(21));     // pushed behind Design by the link
        QCOMPARE(m.items[2].start, kMonday.addDays(63));

        // Example 2: a follow-up by handle, rescheduling what follows.
        r = AI::apply(batch(kAssistantFixture1).operations, m, AI::HandleTable(m));
        m = r.chart;
        QCOMPARE(m.items[1].duration, 56);
        QCOMPARE(m.items[2].start, kMonday.addDays(77));

        // Example 3: a summary made in the same batch as the parent references to it.
        r = AI::apply(batch(kAssistantFixture2).operations, m, AI::HandleTable(m));
        m = r.chart;
        const GanttItem *delivery = nullptr;
        for (const GanttItem &it : m.items)
            if (it.name == QLatin1String("Delivery"))
                delivery = &it;
        QVERIFY(delivery);
        QCOMPARE(m.items[0].parent, delivery->id);
        QCOMPARE(delivery->start, kMonday);                  // spans its children

        // Example 4: resources made and allocated by key, and effort-driven hours.
        r = AI::apply(batch(kAssistantFixture3).operations, m, AI::HandleTable(m));
        m = r.chart;
        QCOMPARE(m.resources.size(), 2);
        QCOMPARE(m.items[1].resourceIDs.size(), 2);
        QCOMPARE(m.items[1].duration, 10);                   // 240h / 32h a day = 8 working days, Mon–Fri

        // Example 5, and the whole-chart commands, which run after every other edit.
        r = AI::apply(batch(kAssistantFixture4).operations, m, AI::HandleTable(m));
        QVERIFY(r.chart.hasBaseline());
        QVERIFY(r.chart.showsBaseline);
        QCOMPARE(r.chart.items[1].resourceIDs.size(), 1);
        QCOMPARE(r.chart.items[1].duration, 40);             // Ana alone: 30 working days, five weeks and a Mon–Fri
        // The baseline was set after the deallocation, so it records the longer span.
        QCOMPARE(*r.chart.items[1].baselineFinish, r.chart.items[1].finish());
    }

    void assistantRefusesWhatItShould()
    {
        ChartModel m = ChartModel::makeNew(kMonday);
        const auto a = task(m, 0, 3);
        auto ops = [](const char *json) { return AI::OperationBatch::fromJson(QJsonDocument::fromJson(json).object()).operations; };
        auto r = AI::apply(ops(kAssistantFixture5), m, AI::HandleTable(m));
        QCOMPARE(r.report.applied, 1);                        // only the delete
        QCOMPARE(r.report.destructiveCount, 1);
        QVERIFY(r.report.problems.join(QLatin1Char('|')).contains(QStringLiteral("unknown reference '#9'")));
        QVERIFY(r.report.problems.join(QLatin1Char('|')).contains(QStringLiteral("must be the first operation")));
        QVERIFY(r.report.problems.join(QLatin1Char('|')).contains(QStringLiteral("unknown kind 'spaceship'")));
        QVERIFY(!r.chart.find(a.id));
    }

    // Layout tidying runs through the menu's commands, after every other edit and in the
    // order given; one that changes nothing is skipped, and Distribute won't run on fewer
    // than three items. The Mac's tidiesTheLayout pins the same case.
    void assistantTidiesTheLayout()
    {
        ChartModel m = ChartModel::makeNew(kMonday);
        m.items = {ruleTask(QStringLiteral("A"), 0, kMonday.addDays(6), 2), ruleTask(QStringLiteral("B"), 2, kMonday, 2),
                   ruleTask(QStringLiteral("C"), 4, kMonday.addDays(2), 2)};
        auto ops = [](const char *json) { return AI::OperationBatch::fromJson(QJsonDocument::fromJson(json).object()).operations; };
        auto r = AI::apply(ops(kAssistantTidy), m, AI::HandleTable(m));
        QCOMPARE(r.report.applied, 3);
        QCOMPARE(r.report.skipped, 2);
        const QString problems = r.report.problems.join(QLatin1Char('|'));
        QVERIFY(problems.contains(QStringLiteral("needs three or more items")));
        QVERIFY(problems.contains(QStringLiteral("already in start order")));
        QCOMPARE(named(r.chart, QStringLiteral("B")).row, 0);
        QCOMPARE(kMonday.daysTo(named(r.chart, QStringLiteral("B")).start), 0);
        QCOMPARE(named(r.chart, QStringLiteral("C")).row, 1);
        QCOMPARE(kMonday.daysTo(named(r.chart, QStringLiteral("C")).start), 3);
        QCOMPARE(named(r.chart, QStringLiteral("A")).row, 2);
        QCOMPARE(kMonday.daysTo(named(r.chart, QStringLiteral("A")).start), 6);
    }

    // A lag set when linking, then changed by linking the same pair again: each places the
    // successor that many working days on. The Mac's setsAndChangesALag.
    void assistantSetsAndChangesALag()
    {
        ChartModel m = ChartModel::makeNew(kMonday);
        m.items = {ruleTask(QStringLiteral("Pour"), 0, kMonday, 2), ruleTask(QStringLiteral("Frame"), 1, kMonday, 5)};
        auto ops = [](const char *json) { return AI::OperationBatch::fromJson(QJsonDocument::fromJson(json).object()).operations; };
        auto r = AI::apply(ops(kAssistantLag), m, AI::HandleTable(m));
        QCOMPARE(r.report.applied, 2);
        QVERIFY2(r.report.problems.isEmpty(), qPrintable(r.report.problems.join(QLatin1Char('|'))));
        QCOMPARE(r.chart.dependencies.size(), 1);
        QCOMPARE(r.chart.lagDays(r.chart.dependencies[0]), std::optional<int>(7));
        QCOMPARE(kMonday.daysTo(named(r.chart, QStringLiteral("Frame")).start), 11); // seven working days after Tuesday
    }

    void assistantReadsRepliesAndSeesTheChart()
    {
        const auto b = AI::JsonExtractor::firstBatch(QStringLiteral(
            "Here's the change.\n```json\n{\"summary\":\"ok\",\"operations\":[{\"op\":\"addItem\",\"kind\":\"task\",\"name\":\"A {b}\"}]}\n```\n"));
        QVERIFY(b);
        QCOMPARE(b->operations.size(), 1);
        QCOMPARE(*b->operations[0].name, QStringLiteral("A {b}"));
        QVERIFY(!AI::JsonExtractor::firstBatch(QStringLiteral("{\"type\":\"result\",\"result\":\"no ops\"}")));
        const auto loose = AI::JsonExtractor::firstBatch(QStringLiteral("Sure: {\"operations\":[]} done"));
        QVERIFY(loose && loose->operations.isEmpty());

        // What the chat shows: the prose without the batch, but a code sample that isn't one stays.
        QCOMPARE(AI::JsonExtractor::prose(QStringLiteral("I need more detail first.\n\n```json\n{\"operations\": []}\n```\n")),
                 QStringLiteral("I need more detail first."));
        QCOMPARE(AI::JsonExtractor::prose(QStringLiteral("Sure: {\"operations\":[]}")), QStringLiteral("Sure:"));
        // The CLI's progress, from its stream-json tool calls, relative to the codebase.
        const QByteArray read = R"({"type":"assistant","message":{"content":[{"type":"tool_use","name":"Read","input":{"file_path":"/src/app/main.cpp"}}]}})";
        QCOMPARE(AI::ClaudeCliBackend::progressStep(read, QStringLiteral("/src/app")), QStringLiteral("Reading main.cpp"));
#ifdef Q_OS_WIN
        // Windows' CLI names files natively, and the drive's case is anyone's guess.
        const QByteArray readNative = R"({"type":"assistant","message":{"content":[{"type":"tool_use","name":"Read","input":{"file_path":"c:\\src\\app\\ui\\main.cpp"}}]}})";
        QCOMPARE(AI::ClaudeCliBackend::progressStep(readNative, QStringLiteral("C:/src/app")), QStringLiteral("Reading ui/main.cpp"));
#endif
        const QByteArray grep = R"({"type":"assistant","message":{"content":[{"type":"text","text":"hm"},{"type":"tool_use","name":"Grep","input":{"pattern":"Scheduler"}}]}})";
        QCOMPARE(AI::ClaudeCliBackend::progressStep(grep, {}), QStringLiteral("Searching for “Scheduler”"));
        QVERIFY(AI::ClaudeCliBackend::progressStep(R"({"type":"result","result":"x"})", {}).isEmpty());
        QVERIFY(PromptBuilder::codebaseInstructions(QStringLiteral("/src/app")).contains(QStringLiteral("attached a folder of source code, /src/app, which")));

        const QString codeSample = QStringLiteral("Use this:\n```json\n{\"name\": \"x\"}\n```");
        QCOMPARE(AI::JsonExtractor::prose(codeSample), codeSample);

        auto r = FileFormat::load(sample());
        QVERIFY(r.project);
        const ChartModel &m = r.project->sheets[0].chart;
        const auto full = AI::ChartSnapshot::encode(m);
        QVERIFY(full.json.toUtf8().size() <= AI::ChartSnapshot::kMaxEncodedLength);
        const QJsonObject o = QJsonDocument::fromJson(full.json.toUtf8()).object();
        QCOMPARE(o.value(QStringLiteral("today")).toString(), QDate::currentDate().toString(Qt::ISODate));
        QVERIFY(o.value(QStringLiteral("items")).toArray().first().toObject().contains(QStringLiteral("slackDays")));
        const auto small = AI::ChartSnapshot::encode(m, 9000);
        QVERIFY(!small.isComplete);
        QVERIFY(small.json.toUtf8().size() <= 9000);
        QVERIFY(small.handles.resolve(QStringLiteral("#298")).ok()); // still names what it didn't list
    }

    void assistantWorksAcrossTabs()
    {
        auto ops = [](const char *json) { return AI::OperationBatch::fromJson(QJsonDocument::fromJson(json).object()).operations; };
        ChartModel plan = ChartModel::makeNew(kMonday);
        task(plan, 0, 5);
        ChartProject p = ChartProject::make(plan);
        const QUuid first = p.activeSheetID;
        auto handles = [](const ChartProject &proj) {
            QHash<QUuid, AI::HandleTable> h;
            for (const ChartSheet &s : proj.sheets)
                h.insert(s.id, AI::HandleTable(s.chart));
            return h;
        };

        // Summarise onto a new tab made in the same reply, filled through its key.
        auto r = AI::apply(ops(kTabsSummarise), p, first, handles(p));
        QVERIFY2(r.report.problems.isEmpty(), qPrintable(r.report.problems.join(QLatin1Char('|'))));
        QCOMPARE(r.report.applied, 5);
        QCOMPARE(r.project.sheets.size(), 2);
        QCOMPARE(r.project.sheets[1].name, QStringLiteral("Overview"));   // right after the conversation's tab
        QCOMPARE(r.project.activeSheetID, first);                         // the conversation's tab stays in front
        const ChartModel &overview = r.project.sheets[1].chart;
        QCOMPARE(overview.items.size(), 2);
        QCOMPARE(overview.dependencies.size(), 1);
        QCOMPARE(overview.items[1].start, kMonday.addDays(21));
        QCOMPARE(r.project.sheets[0].chart.items[0].notes, QStringLiteral("summarised on Overview")); // no sheet: its own tab
        QCOMPARE(r.report.createdSheets.size(), 1);
        p = r.project;

        // Another tab by handle and by name; rename; a copy of a tab mid-batch; and neither a
        // deleteSheet (no such operation) nor an unknown tab can do anything.
        r = AI::apply(ops(kTabsEditOthers), p, first, handles(p));
        QCOMPARE(r.project.sheets.size(), 3);
        QCOMPARE(r.project.sheets[1].name, QStringLiteral("Summary"));
        QCOMPARE(r.project.sheets[1].chart.items[0].name, QStringLiteral("Design phase"));
        QCOMPARE(r.project.sheets[1].chart.items.size(), 3);              // Launch added after the rename
        QCOMPARE(r.project.sheets[2].name, QStringLiteral("Summary draft"));
        QCOMPARE(r.project.sheets[2].chart.items.last().name, QStringLiteral("Launch (draft)")); // copied with Launch in it
        QCOMPARE(r.project.sheets[1].chart.items.last().name, QStringLiteral("Launch"));           // the original untouched
        QVERIFY(r.report.problems.join(QLatin1Char('|')).contains(QStringLiteral("unknown tab 'Nowhere'")));
        QCOMPARE(r.project.sheets[0].chart.items.size(), 1);

        // Importing into a tab the reply just added replaces nothing, so it isn't confirmed.
        r = AI::apply(ops(kTabsImport), p, first, handles(p));
        QVERIFY2(r.report.problems.isEmpty(), qPrintable(r.report.problems.join(QLatin1Char('|'))));
        QVERIFY(!r.report.replacesChart);
        QCOMPARE(r.project.sheets[1].name, QStringLiteral("Imported"));
        QCOMPARE(r.project.sheets[1].chart.items.size(), 2);
        QCOMPARE(r.project.sheets[0].chart.items.size(), 1);

        // The snapshot names every tab and carries the others' schedules while there's room.
        const auto snap = AI::ChartSnapshot::encode(p, first, true);
        const QJsonArray tabs = QJsonDocument::fromJson(snap.json.toUtf8()).object().value(QStringLiteral("tabs")).toArray();
        QCOMPARE(tabs.size(), 2);
        QCOMPARE(tabs[0].toObject().value(QStringLiteral("active")).toBool(), true);
        QCOMPARE(tabs[1].toObject().value(QStringLiteral("h")).toString(), QStringLiteral("$2"));
        QCOMPARE(tabs[1].toObject().value(QStringLiteral("items")).toArray().size(), 2);
        QVERIFY(snap.sheetHandles.value(p.sheets[1].id).resolve(QStringLiteral("#2")).ok());
        const auto tight = AI::ChartSnapshot::encode(p, first, true, snap.json.size() - 200);
        const QJsonObject lean = QJsonDocument::fromJson(tight.json.toUtf8()).object();
        QVERIFY(lean.value(QStringLiteral("tabs")).toArray()[1].toObject().value(QStringLiteral("items")).toArray().size() < 2
                || lean.value(QStringLiteral("tabs")).toArray()[1].toObject().value(QStringLiteral("contentOmitted")).toBool());
        QVERIFY(!AI::ChartSnapshot::encode(p, first, false).json.contains(QStringLiteral("\"tabs\"")));
    }

    // Boxes: the assistant adds them behind everything, with their defaults, and sets their
    // height, outline, and gradient, each clamped. The Mac's drawsBoxes pins the same case.
    void assistantDrawsBoxes()
    {
        ChartModel m = ChartModel::makeNew(kMonday);
        m.items = {ruleTask(QStringLiteral("A"), 0, kMonday, 3)};
        Scheduler::normalize(m);
        const AI::OperationBatch batch = AI::OperationBatch::fromJson(QJsonDocument::fromJson(kAssistantBoxes).object());
        const auto r = AI::apply(batch.operations, m, AI::HandleTable(m));
        QCOMPARE(r.report.applied, 7);
        QVERIFY2(r.report.problems.isEmpty(), qPrintable(r.report.problems.join(QLatin1Char('|'))));
        QStringList order;
        for (const GanttItem &it : r.chart.items)
            order << it.name;
        QCOMPARE(order, (QStringList{QStringLiteral("Bare"), QStringLiteral("Plain"), QStringLiteral("Frame"), QStringLiteral("A")}));

        const GanttItem &frame = named(r.chart, QStringLiteral("Frame"));
        QCOMPARE(frame.kind, ItemKind::Box);
        QCOMPARE(r.chart.projectStart.daysTo(frame.start), 0);
        QCOMPARE(frame.duration, 10);
        QCOMPARE(frame.row, 0);
        QCOMPARE(frame.heightRows, 3.0);
        QCOMPARE(frame.lineWeight, 2.5);
        QVERIFY(frame.themeColor == ThemeColor::palette(1));
        QVERIFY(frame.gradient);
        QVERIFY(Themes::matchesRgb(frame.gradient->color, QColor::fromRgbF(1, 1, 1), 0.001));
        QCOMPARE(frame.gradient->angle, 40.0);

        const GanttItem &plain = named(r.chart, QStringLiteral("Plain"));
        QCOMPARE(plain.duration, 5);
        QCOMPARE(plain.heightRows, 3.0);
        QCOMPARE(plain.lineWeight, 12.0);
        QVERIFY(plain.gradient);
        QCOMPARE(plain.gradient->angle, 270.0);
        QVERIFY(std::abs(plain.gradient->color.redF() - 0.66765) < 0.001);
        QVERIFY(std::abs(plain.gradient->color.greenF() - 0.69412) < 0.001);
        QVERIFY(std::abs(plain.gradient->color.blueF() - 0.72647) < 0.001);

        const GanttItem &bare = named(r.chart, QStringLiteral("Bare"));
        QVERIFY(!bare.gradient);
        QCOMPARE(bare.heightRows, 2.0);
        QVERIFY(!bare.isFilled);
        QCOMPARE(bare.lineWeight, 0.5);            // unfilled, so its 0 is clamped to half a point
        QVERIFY(named(r.chart, QStringLiteral("Frame")).isFilled);

        const QJsonObject snapshot = QJsonDocument::fromJson(AI::ChartSnapshot::encode(r.chart).json.toUtf8()).object();
        QJsonObject frameEntry, bareEntry;
        for (const QJsonValue &v : snapshot[QStringLiteral("items")].toArray()) {
            const QJsonObject o = v.toObject();
            if (o[QStringLiteral("name")].toString() == QLatin1String("Frame"))
                frameEntry = o;
            if (o[QStringLiteral("name")].toString() == QLatin1String("Bare"))
                bareEntry = o;
        }
        QCOMPARE(frameEntry[QStringLiteral("heightRows")].toDouble(), 3.0);
        QCOMPARE(frameEntry[QStringLiteral("lineWeight")].toDouble(), 2.5);
        const QJsonObject gradient = frameEntry[QStringLiteral("gradient")].toObject();
        QCOMPARE(gradient[QStringLiteral("color")].toString(), QStringLiteral("#FFFFFF"));
        QCOMPARE(gradient[QStringLiteral("angle")].toDouble(), 40.0);
        QCOMPARE(bareEntry[QStringLiteral("lineWeight")].toDouble(), 0.5);
        QVERIFY(!bareEntry.contains(QStringLiteral("gradient")));
        QCOMPARE(bareEntry[QStringLiteral("filled")].toBool(true), false);
        QVERIFY(!frameEntry.contains(QStringLiteral("filled")));
    }

    // An unfilled box keeps at least half a point of outline, saves, survives the clipboard
    // with its gradient, passes its fill on through Copy Style, and is hit only near its
    // outline. The Mac's fillIsOptional pins the same rules.
    void boxFillIsOptional()
    {
        GanttItem box = GanttItem::make(ItemKind::Box, kMonday.addDays(1), 2);
        box.lineWeight = 0;
        box.gradient = BoxGradient{QColor(0x20, 0x40, 0x60), 45};
        box.setFilled(false);
        QVERIFY(!box.isFilled);
        QCOMPARE(box.lineWeight, 1.0);
        QCOMPARE(box.minimumBoxOutline(), 0.5);

        ChartModel m = ChartModel::makeNew(kMonday);
        m.items = {box};
        auto reopened = FileFormat::projectFromJson(FileFormat::projectToJson(ChartProject::make(m))).project;
        QVERIFY(reopened);
        QVERIFY(!reopened->activeChart().find(box.id)->isFilled);

        // Through the clipboard, a copy keeps its fill, outline, and gradient.
        ChartModel pasted = m;
        const QList<QUuid> copies = Ops::pasteSubset(pasted, Ops::copySubset(m, {box.id}), 0, 3);
        QCOMPARE(copies.size(), 1);
        const GanttItem &copy = *pasted.find(copies.first());
        QVERIFY(!copy.isFilled);
        QCOMPARE(copy.lineWeight, 1.0);
        QCOMPARE(copy.gradient, box.gradient);
        GanttItem outlineless = GanttItem::make(ItemKind::Box, kMonday, 8);
        outlineless.lineWeight = 0;
        m.items = {outlineless};
        const QList<QUuid> filledCopy = Ops::pasteSubset(m, Ops::copySubset(m, {outlineless.id}), 0, 3);
        QCOMPARE(m.find(filledCopy.first())->lineWeight, 0.0);

        // Hit near the outline, not in the middle of what it frames.
        m.items = {box};
        const ChartMetrics cm = ChartMetrics::forModel(m);
        const QRectF f = Geometry::frame(box, cm);
        QVERIFY(Geometry::hit(box, cm, QPointF(f.left(), f.center().y())));
        QVERIFY(!Geometry::hit(box, cm, f.center()));
        GanttItem filled = box;
        filled.isFilled = true;
        QVERIFY(Geometry::hit(filled, cm, f.center()));

        GanttItem target = GanttItem::make(ItemKind::Box, kMonday, 6);
        ObjectStyle::of(box).applyTo(target);
        QVERIFY(!target.isFilled);

        // A marquee inside a box takes what's there but not the box; one reaching its edge
        // takes it too. The Mac's marqueeTakesABoxOnlyAtItsEdge.
        const QRectF inside = f.adjusted(f.width() / 4, f.height() / 4, -f.width() / 4, -f.height() / 4);
        QVERIFY(!Geometry::touchedByMarquee(box, cm, inside));
        QVERIFY(Geometry::touchedByMarquee(box, cm, inside.adjusted(-f.width(), 0, 0, 0)));
        QVERIFY(!Geometry::touchedByMarquee(box, cm, inside.translated(f.width() * 3, 0)));
        QVERIFY(Geometry::boxSelectionInset(box) > box.lineWeight / 2);
    }

    void boxRoundTripsThroughTheFile()
    {
        ChartModel m = ChartModel::makeNew(kMonday);
        m.items.clear();
        GanttItem box = GanttItem::make(ItemKind::Box, kMonday.addDays(1), 2);
        QCOMPARE(box.duration, 5);
        QCOMPARE(box.heightRows, 2.0);
        QCOMPARE(box.lineWeight, 1.0);
        QVERIFY(!box.gradient);
        box.lineWeight = 0;
        box.heightRows = 4;
        box.gradient = BoxGradient{QColor(0x20, 0x40, 0x60), 135};
        m.items = {box};
        const QJsonObject json = FileFormat::projectToJson(ChartProject::make(m));
        auto itemJson = [](const QJsonObject &root) {
            return root[QStringLiteral("sheets")].toArray()[0].toObject()[QStringLiteral("chart")].toObject()[QStringLiteral("items")]
                .toArray()[0].toObject();
        };
        const QJsonObject saved = itemJson(json);
        QCOMPARE(saved[QStringLiteral("kind")].toString(), QStringLiteral("box"));
        QCOMPARE(saved[QStringLiteral("heightRows")].toDouble(), 4.0);
        QCOMPARE(saved[QStringLiteral("lineWeight")].toDouble(), 0.0);
        QCOMPARE(saved[QStringLiteral("gradient")].toObject()[QStringLiteral("angle")].toDouble(), 135.0);
        auto reopened = FileFormat::projectFromJson(json).project;
        QVERIFY(reopened);
        const GanttItem &back = *reopened->activeChart().find(box.id);
        QCOMPARE(back.kind, ItemKind::Box);
        QCOMPARE(back.start, box.start);
        QCOMPARE(back.duration, 5);
        QCOMPARE(back.row, 2);
        QCOMPARE(back.heightRows, 4.0);
        QCOMPARE(back.lineWeight, 0.0);
        QVERIFY(back.gradient);
        QVERIFY(Themes::matchesRgb(back.gradient->color, QColor(0x20, 0x40, 0x60), 0.001));
        QCOMPARE(back.gradient->angle, 135.0);

        // Removing the gradient removes the key, though the item remembers the JSON it came from.
        ChartProject edited = *reopened;
        GanttItem *item = edited.activeChart().find(box.id);
        item->gradient.reset();
        const QJsonObject resaved = itemJson(FileFormat::projectToJson(edited));
        QVERIFY(!resaved.contains(QStringLiteral("gradient")));
        QVERIFY(!FileFormat::projectFromJson(FileFormat::projectToJson(edited)).project->activeChart().find(box.id)->gradient);

        // An absent weight still reads as an arrow's 2; only a new box starts at 1.
        QJsonObject noWeight = saved;
        noWeight.remove(QStringLiteral("lineWeight"));
        QJsonObject root = json;
        QJsonArray sheets = root[QStringLiteral("sheets")].toArray();
        QJsonObject sheet = sheets[0].toObject();
        QJsonObject chart = sheet[QStringLiteral("chart")].toObject();
        chart[QStringLiteral("items")] = QJsonArray{noWeight};
        sheet[QStringLiteral("chart")] = chart;
        sheets[0] = sheet;
        root[QStringLiteral("sheets")] = sheets;
        QCOMPARE(FileFormat::projectFromJson(root).project->activeChart().find(box.id)->lineWeight, 2.0);
    }

    void themeFillsMissingKindsFromItsBase()
    {
        QJsonObject json = ChartTheme::builtIn(QStringLiteral("blueprint"))->toJson();
        QJsonObject kinds = json[QStringLiteral("kindColors")].toObject();
        QVERIFY(kinds.contains(QStringLiteral("box")));
        kinds.remove(QStringLiteral("box"));
        json[QStringLiteral("kindColors")] = kinds;
        const ChartTheme theme = ChartTheme::fromJson(json);
        QCOMPARE(theme.kindColor(ItemKind::Box).name(QColor::HexRgb).toUpper(), QStringLiteral("#1A3D66"));
        QCOMPARE(ChartTheme::classic().kindColor(ItemKind::Box).name(QColor::HexRgb).toUpper(), QStringLiteral("#E3ECF7"));
    }

    void copyStyleCarriesBoxOutlineAndGradient()
    {
        GanttItem source = GanttItem::make(ItemKind::Box, kMonday, 0);
        source.lineWeight = 4;
        source.gradient = BoxGradient{QColor(0x11, 0x22, 0x33), 30};
        GanttItem target = GanttItem::make(ItemKind::Box, kMonday, 3);
        GanttItem arrow = GanttItem::make(ItemKind::Arrow, kMonday, 6);
        arrow.lineWeight = 7;
        ObjectStyle::of(source).applyTo(target);
        ObjectStyle::of(source).applyTo(arrow);
        QCOMPARE(target.lineWeight, 4.0);
        QCOMPARE(target.gradient, source.gradient);
        QCOMPARE(arrow.lineWeight, 7.0);
        QVERIFY(!arrow.gradient);
        // No gradient travels too.
        ObjectStyle::of(GanttItem::make(ItemKind::Box, kMonday, 9)).applyTo(target);
        QVERIFY(!target.gradient);
        QCOMPARE(target.lineWeight, 1.0);
    }

    // A box spans whole days across and whole rows down from the top of its row.
    void boxFrameIsDaysAndWholeRows()
    {
        ChartModel m = ChartModel::makeNew(kMonday);
        m.items.clear();
        GanttItem box = GanttItem::make(ItemKind::Box, m.projectStart.addDays(1), 2);
        box.duration = 4;
        box.heightRows = 3;
        m.items = {box};
        const ChartMetrics cm = ChartMetrics::forModel(m);
        const QRectF f = Geometry::frame(box, cm);
        QCOMPARE(f.top(), cm.yForRow(2));
        QCOMPARE(f.height(), 3 * cm.rowHeight);
        QCOMPARE(f.left(), cm.xForDate(m.projectStart.addDays(1)));
        QCOMPARE(f.width(), 4 * cm.dayWidth);
        QVERIFY(cm.rowCount >= 5);

        // Remove Empty Rows counts every row it covers; Match Width and Height keep boxes to
        // themselves, taking the largest.
        QCOMPARE(Ops::coveredRows(box), std::make_pair(2, 4));
        GanttItem other = GanttItem::make(ItemKind::Box, m.projectStart, 8);
        other.duration = 9;
        GanttItem textBox = GanttItem::make(ItemKind::TextBox, m.projectStart, 12);
        m.items = {box, other, textBox};
        Ops::matchWidth(m, {box.id, other.id, textBox.id});
        Ops::matchHeight(m, {box.id, other.id, textBox.id});
        QCOMPARE(m.find(box.id)->duration, 9);
        QCOMPARE(m.find(box.id)->heightRows, 3.0);
        QCOMPARE(m.find(other.id)->heightRows, 3.0);
        QCOMPARE(m.find(textBox.id)->widthPoints, 180.0);
        QCOMPARE(m.find(textBox.id)->heightRows, 1.0);
    }

    // Arrange: Bring to Front / Send to Back reorder drawing order, keeping each group's
    // own order. The Mac's zOrderKeepsRelativeOrder pins the same case.
    void zOrderKeepsRelativeOrder()
    {
        ChartModel m = ChartModel::makeNew(QDate(2026, 9, 21));
        m.items.clear();
        QHash<QString, QUuid> id;
        for (const QString &name : {QStringLiteral("A"), QStringLiteral("B"), QStringLiteral("C"), QStringLiteral("D")}) {
            GanttItem it = GanttItem::make(ItemKind::Task, m.projectStart, int(m.items.size()));
            it.name = name;
            id.insert(name, it.id);
            m.items.push_back(it);
        }
        auto names = [](const ChartModel &c) {
            QStringList out;
            for (const GanttItem &it : c.items)
                out << it.name;
            return out;
        };
        ChartModel front = m;
        Ops::bringToFront(front, {id[QStringLiteral("A")], id[QStringLiteral("C")]});
        QCOMPARE(names(front), (QStringList{QStringLiteral("B"), QStringLiteral("D"), QStringLiteral("A"), QStringLiteral("C")}));
        ChartModel back = m;
        Ops::sendToBack(back, {id[QStringLiteral("C")], id[QStringLiteral("D")]});
        QCOMPARE(names(back), (QStringList{QStringLiteral("C"), QStringLiteral("D"), QStringLiteral("A"), QStringLiteral("B")}));
    }

    void pasteRemapsIds()
    {
        ChartModel m = ChartModel::makeNew(kMonday);
        const auto a = task(m, 0, 3), b = task(m, 3, 3);
        link(m, a.id, b.id);
        const QJsonObject payload = Ops::copySubset(m, {a.id, b.id});
        const QList<QUuid> ids = Ops::pasteSubset(m, payload, 1, 1);
        QCOMPARE(ids.size(), 2);
        QCOMPARE(m.items.size(), 4);
        QCOMPARE(m.dependencies.size(), 2);
        QVERIFY(!ids.contains(a.id));
        QCOMPARE(m.find(ids[0])->start, kMonday.addDays(1));
        QCOMPARE(m.find(ids[0])->row, 1);
    }

    // The assistant prepares the page: setPage and an item's labelPosition, with its refusals,
    // the chart state, and the review line. The Mac's theAssistantPreparesThePage pins the same.
    void assistantPreparesThePage()
    {
        ChartModel m = ChartModel::makeNew(kMonday);
        m.items.clear();
        int row = 0;
        for (const char *name : {"Plan", "Build", "Ship"}) {
            GanttItem t = GanttItem::make(ItemKind::Task, kMonday, row++);
            t.name = QString::fromUtf8(name);
            t.duration = 5;
            m.items.push_back(t);
        }
        Scheduler::normalize(m);
        const auto batch = AI::OperationBatch::fromJson(QJsonDocument::fromJson(kReadyForSlides).object());
        const auto r = AI::apply(batch.operations, m, AI::HandleTable(m));
        const PageSettings &page = r.chart.page;
        QVERIFY(page.showsTitleBlock);
        QCOMPARE(page.title, std::optional<QString>(QStringLiteral("Retrofit: plan of record")));
        QCOMPARE(page.subtitle, QStringLiteral("Steering committee"));
        // A date on its own means a fixed date.
        QVERIFY(page.date == TitleDate::Fixed);
        QCOMPARE(page.fixedDate, std::optional<QDate>(QDate(2026, 9, 29)));
        QVERIFY(page.slideFrame == SlideFrame::Widescreen);
        QVERIFY(page.labelPosition == LabelPosition::Beside);
        QVERIFY(page.labelShowsProgress);
        auto named = [&](const QString &n) { return *std::find_if(r.chart.items.begin(), r.chart.items.end(), [&](const GanttItem &it) { return it.name == n; }); };
        QVERIFY(named(QStringLiteral("Build")).labelPosition == LabelPosition::Inside);
        QVERIFY(!named(QStringLiteral("Ship")).labelPosition);
        const QString problems = r.report.problems.join(QStringLiteral("; "));
        QVERIFY2(problems.contains(QStringLiteral("no label position 'sideways'")), qPrintable(problems));
        QVERIFY2(problems.contains(QStringLiteral("no slideFrame 'cinema'")), qPrintable(problems));

        // The chart state says what's set.
        const QString snapshot = AI::ChartSnapshot::encode(r.chart).json;
        QVERIFY(snapshot.contains(QStringLiteral("\"slideFrame\":\"widescreen\"")));
        QVERIFY(snapshot.contains(QStringLiteral("\"labelPosition\":\"inside\"")));
        QVERIFY(!AI::ChartSnapshot::encode(m).json.contains(QStringLiteral("\"page\"")));

        const QStringList lines = AI::Describer::describe(batch.operations, m, AI::HandleTable(m));
        QVERIFY2(lines.first().startsWith(QStringLiteral("Show the title block, title it “Retrofit: plan of record”")), qPrintable(lines.first()));
        QVERIFY(lines.first().contains(QStringLiteral("frame it Widescreen 16:9")));
    }

    // The title block and slide frame (PageSettings). The Mac's PageSetup tests pin the same.

    // Every setting round-trips under the chart's "page" key, in the Mac's schema.
    void titlePageSettingsRoundTrip()
    {
        ChartModel m = ChartModel::makeNew(kMonday);
        m.page.showsTitleBlock = true;
        m.page.title = QStringLiteral("Steering Committee");
        m.page.subtitle = QStringLiteral("Status for Tuesday");
        m.page.date = TitleDate::Fixed;
        m.page.fixedDate = QDate(2026, 9, 25);
        m.page.slideFrame = SlideFrame::Standard;
        const QJsonObject root = FileFormat::projectToJson(ChartProject::make(m));
        const QJsonObject page = root[QStringLiteral("sheets")].toArray()[0].toObject()[QStringLiteral("chart")]
                                     .toObject()[QStringLiteral("page")].toObject();
        QCOMPARE(page[QStringLiteral("showsTitleBlock")].toBool(), true);
        QCOMPARE(page[QStringLiteral("title")].toString(), QStringLiteral("Steering Committee"));
        QCOMPARE(page[QStringLiteral("date")].toString(), QStringLiteral("fixed"));
        QCOMPARE(page[QStringLiteral("slideFrame")].toString(), QStringLiteral("standard"));
        QVERIFY(QDateTime::fromString(page[QStringLiteral("fixedDate")].toString(), Qt::ISODate).isValid());

        const auto r = FileFormat::projectFromJson(root);
        QVERIFY(r.project);
        const PageSettings &read = r.project->activeChart().page;
        QCOMPARE(read.showsTitleBlock, true);
        QCOMPARE(read.title, std::optional<QString>(QStringLiteral("Steering Committee")));
        QCOMPARE(read.subtitle, QStringLiteral("Status for Tuesday"));
        QCOMPARE(read.date, TitleDate::Fixed);
        QCOMPARE(read.fixedDate, std::optional<QDate>(QDate(2026, 9, 25)));
        QCOMPARE(read.slideFrame, SlideFrame::Standard);
    }

    // A file from before page settings opens with the defaults, a chart that never touched them
    // is written without the key, and a value this build doesn't know falls back.
    void titlePageSettingsDefaultWhenAbsent()
    {
        const QJsonObject root = FileFormat::projectToJson(ChartProject::make(ChartModel::makeNew(kMonday)));
        const QJsonObject chart = root[QStringLiteral("sheets")].toArray()[0].toObject()[QStringLiteral("chart")].toObject();
        QVERIFY(!chart.contains(QStringLiteral("page")));
        const auto r = FileFormat::projectFromJson(root);
        QVERIFY(r.project);
        QVERIFY(r.project->activeChart().page.isDefault());
        QCOMPARE(r.project->activeChart().page, PageSettings());

        const PageSettings odd = PageSettings::fromJson(QJsonObject{{QStringLiteral("slideFrame"), QStringLiteral("cinema")},
                                                                     {QStringLiteral("date"), QStringLiteral("tomorrow")},
                                                                     {QStringLiteral("labelPosition"), QStringLiteral("beside")}});
        QCOMPARE(odd.slideFrame, SlideFrame::None);
        QCOMPARE(odd.date, TitleDate::None);
        // A field a later build adds is kept.
        QCOMPARE(odd.toJson()[QStringLiteral("labelPosition")].toString(), QStringLiteral("beside"));
    }

    // The title is the tab's name until one is typed, and renaming the tab renames it.
    void titleFollowsTheTabName()
    {
        Document doc(ChartProject::make(ChartModel::makeNew(kMonday)));
        const QUuid tab = doc.project().activeSheetID;
        QCOMPARE(doc.model().resolvedPageTitle(), QStringLiteral("Chart 1"));
        doc.applyProject(QStringLiteral("Rename"), [&](ChartProject &p) { p.renameSheet(tab, QStringLiteral("Roadmap")); });
        QCOMPARE(doc.model().resolvedPageTitle(), QStringLiteral("Roadmap"));
        doc.apply(QStringLiteral("Change Title"), [](ChartModel &m) { m.page.title = QStringLiteral("  "); });
        QCOMPARE(doc.model().resolvedPageTitle(), QStringLiteral("Roadmap")); // blank still follows
        doc.apply(QStringLiteral("Change Title"), [](ChartModel &m) { m.page.title = QStringLiteral("Q4 Plan"); });
        QCOMPARE(doc.model().resolvedPageTitle(), QStringLiteral("Q4 Plan"));
        doc.applyProject(QStringLiteral("Rename"), [&](ChartProject &p) { p.renameSheet(tab, QStringLiteral("Later")); });
        QCOMPARE(doc.model().resolvedPageTitle(), QStringLiteral("Q4 Plan"));
        // A tab read from a file knows its name too.
        const auto r = FileFormat::projectFromJson(FileFormat::projectToJson(doc.project()));
        QCOMPARE(r.project->activeChart().tabName, QStringLiteral("Later"));
        ChartModel untitled;
        QCOMPARE(untitled.resolvedPageTitle(), QStringLiteral("Untitled"));
    }

    // The block adds its height above the timeline and header; a subtitle adds a line.
    void titleBlockAddsItsHeightAboveTheHeader()
    {
        ChartModel m = ChartModel::makeNew(kMonday);
        m.showsTimeline = true;
        const ChartMetrics plain = ChartMetrics::forModel(m);
        QCOMPARE(plain.titleBlockHeight, 0.0);
        m.page.showsTitleBlock = true;
        const ChartMetrics titled = ChartMetrics::forModel(m);
        // 14 + ceil(26 × 1.25) + 12 under Classic's text scale of 1.
        QCOMPARE(titled.titleBlockHeight, 14.0 + 33 + 12);
        QCOMPARE(titled.timelineTop(), titled.titleBlockHeight);
        QCOMPARE(titled.headerTop(), titled.titleBlockHeight + titled.timelineHeight);
        QCOMPARE(titled.gridTop(), plain.gridTop() + titled.titleBlockHeight);
        m.page.subtitle = QStringLiteral("For the steering committee");
        QCOMPARE(ChartMetrics::forModel(m).titleBlockHeight, titled.titleBlockHeight + 4 + 17); // gap + ceil(13 × 1.3)
        m.page.subtitle = QStringLiteral("   ");
        QCOMPARE(ChartMetrics::forModel(m).titleBlockHeight, titled.titleBlockHeight);
    }
    // The plan summary in the chart inspector and the assistant's chart state: the Mac's
    // PlanSummaryTests, case for case.
    void summaryCountsThePlan()
    {
        const PlanSummary sum = PlanSummary::compute(summaryChart());
        QCOMPARE(sum.tasks, 4);
        QCOMPARE(sum.milestones, 1);
        QCOMPARE(sum.summaries, 1);
        QCOMPARE(sum.resources, 2);
        QCOMPARE(sum.people, 4.0);
    }

    // Work is what the resource graph counts: a day of each resource per task it's on,
    // double-booking included, and hours nobody is on apart.
    void summaryCountsWorkAsTheResourceGraphDoes()
    {
        const ChartModel m = summaryChart();
        const PlanSummary sum = PlanSummary::compute(m);
        QCOMPARE(sum.hours, 40.0 + 24 + 120);
        QCOMPARE(sum.unstaffedHours, 16.0);
        const auto graph = ResourceUtilization::compute(m, m.projectStart, 17, ResourceGraphUnit::HoursPerDay);
        double total = 0;
        for (const auto &d : graph.days)
            total += d.total();
        QCOMPARE(sum.hours, total);
        // 23 person-days over 13 working days.
        QVERIFY(std::abs(sum.fullTimeEquivalents - 23.0 / 13.0) < 0.0001);
    }

    // The span runs from the first start to the last day worked, with decorations left
    // out, and names the milestone's own day.
    void summarySpanNamesTheLastDayWorked()
    {
        const ChartModel m = summaryChart();
        const PlanSummary sum = PlanSummary::compute(m);
        QCOMPARE(sum.firstDay, std::optional<int>(0));
        QCOMPARE(sum.lastDay, std::optional<int>(16));
        QCOMPARE(sum.calendarDays, 17);
        QCOMPARE(sum.workingDays, 13);
        const QLocale locale;
        QCOMPARE(sum.spanText(m), locale.toString(kMonday, QStringLiteral("d MMM")) + QStringLiteral(" – ")
                                      + locale.toString(QDate(2026, 10, 7), QStringLiteral("d MMM yyyy")));
        QCOMPARE(PlanSummary::format(184), QStringLiteral("184"));
        QCOMPARE(PlanSummary::format(23.0 / 13.0), locale.toString(1.8, 'f', 1));
    }

    void summaryOfAnEmptyPlanHasNothingScheduled()
    {
        ChartModel m = ChartModel::makeNew(kMonday);
        m.items.clear();
        const PlanSummary sum = PlanSummary::compute(m);
        QCOMPARE(sum.tasks, 0);
        QVERIFY(!sum.firstDay);
        QCOMPARE(sum.hours, 0.0);
        QCOMPARE(sum.fullTimeEquivalents, 0.0);
        QVERIFY(sum.spanText(m).isEmpty());
    }

    // The assistant sees the same figures.
    void summaryIsInTheAssistantsChartState()
    {
        const QString json = AI::ChartSnapshot::encode(summaryChart()).json;
        QVERIFY(json.contains(QStringLiteral("\"summary\":{")));
        QVERIFY(json.contains(QStringLiteral("\"hours\":184")));
        QVERIFY(json.contains(QStringLiteral("\"unstaffedHours\":16")));
        QVERIFY(json.contains(QStringLiteral("\"fte\":1.77")));
        QVERIFY(json.contains(QStringLiteral("\"workingDays\":13")));
    }

    // The design review the assistant is handed: the Mac's DesignReviewTests, case for case,
    // on the same charts.
    void designReviewFindsEachKindOfProblem()
    {
        using DesignReview::Kind;
        const ChartModel m = untidyChart();
        const DesignReview::Review review = DesignReview::review(m);

        const auto collisions = findingsOf(Kind::LabelCollision, review);
        QVERIFY(!collisions.isEmpty());
        QCOMPARE(namesOf(collisions.first(), m),
                 (QStringList{QStringLiteral("Commission the second test rig"), QStringLiteral("Other")}));
        const auto truncated = findingsOf(Kind::LabelTruncated, review);
        QCOMPARE(truncated.size(), 1);
        QCOMPARE(namesOf(truncated.first(), m), QStringList{QStringLiteral("Regression suite for the planner")});

        const auto offPalette = findingsOf(Kind::OffPalette, review);
        QCOMPARE(offPalette.size(), 3);
        QVERIFY2(offPalette[0].detail.contains(QStringLiteral("almost exactly palette3")), qPrintable(offPalette[0].detail));
        QCOMPARE(offPalette[0].fix, QStringLiteral("updateItem color palette3, so it follows the theme"));
        QVERIFY(offPalette[1].detail.startsWith(QStringLiteral("#123456")));
        const auto many = findingsOf(Kind::ManyCustomColours, review);
        QCOMPARE(many.size(), 1);
        QCOMPARE(namesOf(many.first(), m),
                 (QStringList{QStringLiteral("Nearly"), QStringLiteral("Navy"), QStringLiteral("Magenta")}));

        const auto unanchored = findingsOf(Kind::Unanchored, review);
        QCOMPARE(unanchored.size(), 1);
        QCOMPARE(namesOf(unanchored.first(), m), QStringList{QStringLiteral("Stray note")});
        const auto overlapping = findingsOf(Kind::OverlappingBars, review);
        QCOMPARE(overlapping.size(), 1);
        QCOMPARE(namesOf(overlapping.first(), m), (QStringList{QStringLiteral("First"), QStringLiteral("Second")}));
        const auto gaps = findingsOf(Kind::EmptyRows, review);
        QVERIFY(!gaps.isEmpty());
        QVERIFY2(gaps.first().detail.startsWith(QStringLiteral("12 empty rows, 8–19")), qPrintable(gaps.first().detail));
        QCOMPARE(gaps.first().fix, QStringLiteral("removeEmptyRows"));
        const auto fonts = findingsOf(Kind::TooManyFonts, review);
        QCOMPARE(fonts.size(), 1);
        QCOMPARE(namesOf(fonts.first(), m), (QStringList{QStringLiteral("Nearly"), QStringLiteral("Navy")}));

        // Kinds come in a fixed order, so the same chart always reads the same.
        for (int i = 1; i < review.findings.size(); ++i)
            QVERIFY(int(review.findings[i - 1].kind) <= int(review.findings[i].kind));
    }

    // An anchored note is attached, however far away; a tidy chart has nothing to say.
    void designReviewOfATidyChartHasNoFindings()
    {
        ChartModel m = ChartModel::makeNew(kMonday);
        m.items.clear();
        const GanttItem build = reviewItem(ItemKind::Task, "Build", 0, 0, 10);
        GanttItem note = reviewItem(ItemKind::Callout, "Owner: Priya", 1, 3, 3);
        note.anchorItem = build.id;
        m.items = {build, reviewItem(ItemKind::Milestone, "Done", 1, 16, 0), note};
        const DesignReview::Review review = DesignReview::review(m);
        QStringList details;
        for (const auto &f : review.findings)
            details << f.detail;
        QVERIFY2(review.findings.isEmpty(), qPrintable(details.join(QStringLiteral("; "))));
        QVERIFY(!AI::ChartSnapshot::encode(m).json.contains(QStringLiteral("designReview")));
    }

    // A very untidy chart lists 25 and counts the rest, the kinds taking turns so one kind
    // can't crowd out another.
    void designReviewIsCappedFairly()
    {
        ChartModel m = ChartModel::makeNew(kMonday);
        m.items.clear();
        for (int row = 0; row < 30; ++row) {
            m.items.push_back(reviewItem(ItemKind::Task, qPrintable(QStringLiteral("A%1").arg(row)), row, 0, 5));
            m.items.push_back(reviewItem(ItemKind::Task, qPrintable(QStringLiteral("B%1").arg(row)), row, 2, 5));
        }
        m.items.push_back(reviewItem(ItemKind::Text, "Stray note", 29, 100, 3));
        const DesignReview::Review review = DesignReview::review(m);
        QCOMPARE(review.findings.size(), DesignReview::kLimit);
        QCOMPARE(review.omitted, 6);
        QCOMPARE(findingsOf(DesignReview::Kind::OverlappingBars, review).size(), 24);
        QCOMPARE(findingsOf(DesignReview::Kind::Unanchored, review).size(), 1);
    }

    // Two labels running into each other are one finding, not two.
    void designReviewReportsAMutualCollisionOnce()
    {
        ChartModel m = ChartModel::makeNew(kMonday);
        m.items.clear();
        GanttItem left = reviewItem(ItemKind::Task, "Commission the second test rig", 0, 10, 1);
        left.labelPosition = LabelPosition::Beside;
        GanttItem right = reviewItem(ItemKind::Task, "Decommission the first test rig", 0, 20, 1);
        right.labelPosition = LabelPosition::Before;
        m.items = {left, right};
        QCOMPARE(findingsOf(DesignReview::Kind::LabelCollision, DesignReview::review(m)).size(), 1);
    }

    // The assistant sees the findings by handle.
    void designReviewIsInTheAssistantsChartState()
    {
        const ChartModel m = untidyChart();
        const QString json = AI::ChartSnapshot::encode(m).json;
        QVERIFY(json.contains(QStringLiteral("\"designReview\":{\"findings\":[")));
        QVERIFY(json.contains(QStringLiteral("\"items\":[\"#4\",\"#5\"],\"kind\":\"overlappingBars\"")));
        QVERIFY(!AI::ChartSnapshot::encode(m, AI::ChartSnapshot::kMaxEncodedLength, false).json.contains(QStringLiteral("designReview")));
        QVERIFY(PromptBuilder::chartGuide().contains(QStringLiteral("Design review: <chart_state>'s \"designReview\"")));
    }

    // The sample plan, for comparing with the Mac's findings on the same file (logged, since
    // label geometry differs a little between the platforms' fonts).
    void designReviewOfTheSample()
    {
        const auto loaded = FileFormat::load(sample());
        QVERIFY2(loaded.project, qPrintable(loaded.error));
        const DesignReview::Review review = DesignReview::review(loaded.project->activeChart());
        QVERIFY(review.findings.size() <= DesignReview::kLimit);
        QStringList counts;
        for (DesignReview::Kind kind : DesignReview::kAllKinds)
            if (const auto n = findingsOf(kind, review).size())
                counts << QStringLiteral("%1 %2").arg(DesignReview::key(kind)).arg(n);
        qInfo().noquote() << "retrofit sample:" << counts.join(QStringLiteral(", ")) << "omitted" << review.omitted;
    }
    // The label column (v0.59): the Mac's LabelColumnTests, case for case, on the same chart.
    // Each row's schedule items by name, indented by nesting, summaries semibold;
    // decorations and empty rows left out; a shared row in start order.
    void labelColumnListsEachRowsItems()
    {
        const auto layout = labelColumnOf(labelColumnChart());
        QVERIFY(layout);
        QStringList names;
        QList<int> rows, depths;
        QList<bool> summaries;
        for (const LabelColumn::Row &r : layout->rows) {
            names << r.name;
            rows << r.row;
            depths << r.depth;
            summaries << r.isSummary;
        }
        QCOMPARE(names, (QStringList{QStringLiteral("Discovery"), QStringLiteral("Stakeholder interviews"),
                                     QStringLiteral("Requirements baseline"), QStringLiteral("Signed off"),
                                     QStringLiteral("Build A, Build B")}));
        QCOMPARE(rows, (QList<int>{0, 1, 2, 3, 5}));
        QCOMPARE(depths, (QList<int>{0, 1, 1, 1, 0}));
        QCOMPARE(summaries, (QList<bool>{true, false, false, false, false}));
        QCOMPARE(layout->columns.size(), 1);
        QCOMPARE(layout->columns.first().title, QStringLiteral("Name"));
        ChartModel off = labelColumnChart();
        off.page.showsLabelColumn = false;
        QVERIFY(!labelColumnOf(off));
    }

    // The label details become columns, Finish naming the last day worked; a shared row
    // gives its span but no single duration or progress.
    void labelColumnDetailsBecomeColumns()
    {
        ChartModel m = labelColumnChart();
        m.page.labelShowsDates = true;
        m.page.labelShowsDuration = true;
        m.page.labelShowsProgress = true;
        const auto layout = labelColumnOf(m);
        QVERIFY(layout);
        QStringList titles;
        for (const LabelColumn::Column &c : layout->columns)
            titles << c.title;
        QCOMPARE(titles, (QStringList{QStringLiteral("Name"), QStringLiteral("Start"), QStringLiteral("Finish"),
                                      QStringLiteral("Duration"), QStringLiteral("% Complete")}));
        const QLocale loc;
        auto day = [&](int offset) { return loc.toString(kMonday.addDays(offset), QStringLiteral("d MMM")); };
        QCOMPARE(layout->rows[2].details, (QStringList{day(5), day(14), QStringLiteral("10d"), QStringLiteral("80%")}));
        QCOMPARE(layout->rows[3].details, (QStringList{day(15), day(15), QString(), QString()}));
        QCOMPARE(layout->rows[4].details, (QStringList{day(16), day(22), QString(), QString()}));
        // And they leave the labels, which no longer carry them.
        QCOMPARE(LabelPlacement::labelText(m, labelColumnItem(m, QStringLiteral("Requirements baseline"))),
                 QStringLiteral("Requirements baseline"));
    }

    // With the column showing, bars on Automatic go quiet; an item's own position still holds.
    void labelColumnBarsGoQuiet()
    {
        ChartModel m = labelColumnChart();
        const ChartMetrics cm = ChartMetrics::forModel(m);
        auto spot = [&](const QString &name) {
            const GanttItem &it = labelColumnItem(m, name);
            return LabelPlacement::place(m, it, Geometry::frame(it, cm))->spot;
        };
        QVERIFY(spot(QStringLiteral("Stakeholder interviews")) == LabelPlacement::Spot::Hidden);
        QVERIFY(spot(QStringLiteral("Discovery")) == LabelPlacement::Spot::Hidden);
        labelColumnItem(m, QStringLiteral("Signed off")).labelPosition = LabelPosition::Beside;
        QVERIFY(spot(QStringLiteral("Signed off")) == LabelPlacement::Spot::Beside);
        // Nothing left on the bars to collide.
        for (const DesignReview::Finding &f : DesignReview::review(m).findings)
            QVERIFY(f.kind != DesignReview::Kind::LabelCollision);
    }

    // The name column fits its longest name, up to 240 points, then "…".
    void labelColumnLongNamesEndInAnEllipsis()
    {
        ChartModel m = labelColumnChart();
        const QString longName =
            QStringLiteral("Stakeholder interviews across every operating region, depot, and partner fleet");
        labelColumnItem(m, QStringLiteral("Stakeholder interviews")).name = longName;
        const auto layout = labelColumnOf(m);
        QVERIFY(layout);
        QCOMPARE(layout->columns.first().width, LabelColumn::kMaxNameWidth);
        const QString fitted = layout->fittedName(layout->rows[1]);
        QVERIFY2(fitted.endsWith(QStringLiteral("…")) && fitted.size() < longName.size(), qPrintable(fitted));
        QCOMPARE(layout->fittedName(layout->rows[0]), QStringLiteral("Discovery"));
    }

    // A picture carries the column at its left edge, just before the content; a selection's
    // picture doesn't.
    // The column is a band of the page at its left edge, like the timeline and utilisation
    // bands (v0.65): the chart's days begin 16 points after it, it scrolls with the page, and a
    // whole chart's picture reaches back to take it in. A selection's picture doesn't carry it.
    // The Mac's theColumnIsABandOfThePage pins the same case.
    void labelColumnIsABandOfThePage()
    {
        ChartModel m = labelColumnChart();
        const ChartMetrics cm = ChartMetrics::forModel(m);
        const auto column = labelColumnOf(m);
        QVERIFY(column);
        QCOMPARE(cm.leadingWidth, column->width() + LabelColumn::kGap);
        QCOMPARE(cm.xForDate(cm.origin), cm.leadingWidth);
        m.page.showsLabelColumn = false;
        const ChartMetrics plain = ChartMetrics::forModel(m);
        QCOMPARE(plain.leadingWidth, 0.0);
        QCOMPARE(plain.xForDate(plain.origin), 0.0);
        const GanttItem &build = labelColumnItem(m, QStringLiteral("Build A"));
        QVERIFY(std::abs(cm.xForDate(build.start) - plain.xForDate(build.start) - cm.leadingWidth) < 0.001);

        m.page.showsLabelColumn = true;
        QCOMPARE(ChartPicture::contentRect(m, cm).left(), 0.0);
        const QByteArray markup = ChartPicture::data(m, ChartPicture::Format::Svg);
        QVERIFY(markup.contains(">Name<") && markup.contains(">Stakeholder interviews<"));
        const QByteArray selection =
            ChartPicture::data(m, ChartPicture::Format::Svg, {labelColumnItem(m, QStringLiteral("Discovery")).id});
        QVERIFY(!selection.contains(">Name<"));
    }

    // Saved under `page`, and the assistant can switch it.
    void labelColumnIsSavedAndTheAssistantSwitchesIt()
    {
        const QJsonObject json = FileFormat::projectToJson(ChartProject::make(labelColumnChart()));
        const auto reopened = FileFormat::projectFromJson(json);
        QVERIFY(reopened.project);
        QVERIFY(reopened.project->activeChart().page.showsLabelColumn);
        // Written only when on.
        ChartModel plain = labelColumnChart();
        plain.page.showsLabelColumn = false;
        plain.page.labelShowsDuration = true; // so the page is saved at all
        QVERIFY(!QJsonDocument(FileFormat::projectToJson(ChartProject::make(plain))).toJson().contains("showsLabelColumn"));
        plain.page.labelShowsDuration = false;

        const auto batch = AI::OperationBatch::fromJson(QJsonDocument::fromJson(kLabelColumn).object());
        const auto r = AI::apply(batch.operations, plain, AI::HandleTable(plain));
        QVERIFY(r.chart.page.showsLabelColumn && r.chart.page.labelShowsDates);
        QVERIFY(AI::ChartSnapshot::encode(r.chart).json.contains(QStringLiteral("\"labelColumn\":true")));
        const QStringList lines = AI::Describer::describe(batch.operations, plain, AI::HandleTable(plain));
        QCOMPARE(lines.first(), QStringLiteral("Show the label column, show dates on labels"));
        QVERIFY(PromptBuilder::chartGuide().contains(QStringLiteral("showLabelColumn puts the names in a table")));
    }

    // The time scale (v0.60). The Mac's TimeScaleTests pin the same.

    // Fiscal quarters and years are named by the year they end in; January is the calendar's.
    void timeScaleLabels()
    {
        QCOMPARE(TimeScale::quarterLabel(QDate(2026, 7, 1), 7), QStringLiteral("Q1 FY27"));
        QCOMPARE(TimeScale::yearLabel(QDate(2026, 7, 1), 7), QStringLiteral("FY27"));
        QCOMPARE(TimeScale::quarterLabel(QDate(2026, 6, 30), 7), QStringLiteral("Q4 FY26"));
        QCOMPARE(TimeScale::yearLabel(QDate(2026, 6, 30), 7), QStringLiteral("FY26"));
        QCOMPARE(TimeScale::quarterLabel(QDate(2026, 8, 15), 1), QStringLiteral("Q3 2026"));
        QCOMPARE(TimeScale::yearLabel(QDate(2026, 8, 15), 1), QStringLiteral("2026"));
        QCOMPARE(TimeScale::quarterLabel(QDate(2026, 9, 30), 10), QStringLiteral("Q4 FY26"));
        QCOMPARE(TimeScale::quarterLabel(QDate(2026, 10, 1), 10), QStringLiteral("Q1 FY27"));
        QCOMPARE(TimeScale::quarterStart(QDate(2026, 9, 30), 10), QDate(2026, 7, 1));
        QCOMPARE(TimeScale::yearStart(QDate(2026, 9, 30), 10), QDate(2025, 10, 1));
        QVERIFY(TimeScale::isQuarterStart(QDate(2026, 4, 1), 7));
        QVERIFY(!TimeScale::isQuarterStart(QDate(2026, 5, 1), 7));
        QVERIFY(TimeScale::isYearStart(QDate(2026, 7, 1), 7));

        QCOMPARE(TimeScale::weekLabel(QDate(2026, 9, 14), WeekLabels::Number), QStringLiteral("W38"));
        QCOMPARE(TimeScale::weekLabel(QDate(2026, 12, 28), WeekLabels::Number), QStringLiteral("W53"));
        QCOMPARE(TimeScale::weekLabel(QDate(2027, 1, 4), WeekLabels::Number), QStringLiteral("W1"));
        QCOMPARE(TimeScale::weekLabel(QDate(2026, 9, 14), WeekLabels::Date),
                 QLocale().toString(QDate(2026, 9, 14), QStringLiteral("d MMM")));
    }

    // With weekends hidden, Saturday and Sunday take no width, and every mapping skips them.
    void hiddenWeekendsFoldTheAxis()
    {
        const QDate mon(2026, 9, 14);
        ChartMetrics cm;
        cm.origin = mon;
        cm.dayWidth = 36;
        cm.dayCount = 60;
        cm.hidesWeekends = true;
        QCOMPARE(cm.xForDate(mon), 0.0);
        QCOMPARE(cm.xForDate(QDate(2026, 9, 19)), 180.0); // Saturday
        QCOMPARE(cm.xForDate(QDate(2026, 9, 20)), 180.0); // Sunday
        QCOMPARE(cm.xForDate(QDate(2026, 9, 21)), 180.0); // Monday
        QCOMPARE(cm.xForDate(QDate(2026, 9, 22)), 216.0);
        // Sixty days from a Monday are eight weeks and four days: 44 columns.
        QCOMPARE(cm.width(), 44 * 36.0);

        GanttItem fortnight = GanttItem::make(ItemKind::Task, mon, 0);
        fortnight.duration = 14;
        QCOMPARE(Geometry::frame(fortnight, cm).width(), 360.0);
        GanttItem saturday = GanttItem::make(ItemKind::Task, QDate(2026, 9, 19), 0);
        saturday.duration = 1;
        QCOMPARE(Geometry::frame(saturday, cm).left(), 180.0);
        QVERIFY(Geometry::frame(saturday, cm).width() > 0); // a sliver, not nothing

        // A boundary is the Monday's start, or as an end, the Friday's.
        QCOMPARE(cm.dateAt(180), QDate(2026, 9, 21));
        QCOMPARE(QDate::fromJulianDay(qint64(cm.absoluteDayAt(180))), QDate(2026, 9, 21));
        QCOMPARE(QDate::fromJulianDay(qint64(cm.absoluteDayAt(180, true))), QDate(2026, 9, 19));
        QCOMPARE(cm.dateAt(179), QDate(2026, 9, 18));
        QCOMPARE(cm.dateAtBoundary(170), QDate(2026, 9, 21));

        // Moving steps by weekdays; a move of nothing leaves a weekend start alone.
        QCOMPARE(cm.shifted(QDate(2026, 9, 18), 1), QDate(2026, 9, 21));
        QCOMPARE(cm.shifted(QDate(2026, 9, 21), -1), QDate(2026, 9, 18));
        QCOMPARE(cm.shifted(QDate(2026, 9, 19), 0), QDate(2026, 9, 19));
        QCOMPARE(cm.shifted(QDate(2026, 9, 19), 1), QDate(2026, 9, 22));
        QCOMPARE(cm.shifted(QDate(2026, 9, 18), 5), QDate(2026, 9, 25));

        // The same chart with weekends shown is a day a column, as ever.
        cm.hidesWeekends = false;
        QCOMPARE(cm.xForDate(QDate(2026, 9, 19)), 180.0);
        QCOMPARE(cm.xForDate(QDate(2026, 9, 20)), 216.0);
        QCOMPARE(cm.width(), 60 * 36.0);
        QCOMPARE(cm.shifted(QDate(2026, 9, 18), 1), QDate(2026, 9, 19));

        // And forModel reads the setting off the page.
        ChartModel m = ChartModel::makeNew(mon);
        m.projectEnd = mon.addDays(30);
        m.page.hidesWeekends = true;
        const ChartMetrics fromModel = ChartMetrics::forModel(m);
        QCOMPARE(fromModel.dayCount, 60);
        QCOMPARE(fromModel.width(), 44 * 36.0);

        // A move commits in columns.
        GanttItem friday = GanttItem::make(ItemKind::Task, QDate(2026, 9, 18), 0);
        friday.duration = 2;
        m.items.push_back(friday);
        Ops::shiftItems(m, {friday.id}, 1, 0);
        QCOMPARE(m.find(friday.id)->start, QDate(2026, 9, 21));
        QCOMPARE(m.find(friday.id)->duration, 2);
    }

    // Quarter joins the header's levels between month and year.
    void headerResolutionIncludesQuarters()
    {
        ChartMetrics cm;
        const std::pair<double, Resolution> cases[] = {{36, Resolution::Day},   {5, Resolution::Week},
                                                       {1.5, Resolution::Month}, {0.5, Resolution::Quarter},
                                                       {0.2, Resolution::Year}};
        for (const auto &[width, expected] : cases) {
            cm.dayWidth = width;
            QVERIFY2(cm.resolution() == expected, qPrintable(QString::number(width)));
        }
    }

    // The three settings round-trip under "page", and a chart without them saves without the keys.
    void timeScaleSettingsRoundTrip()
    {
        ChartModel m = ChartModel::makeNew(kMonday);
        m.page.hidesWeekends = true;
        m.page.weekLabels = WeekLabels::Number;
        m.page.fiscalYearStartMonth = 7;
        const QJsonObject root = FileFormat::projectToJson(ChartProject::make(m));
        const QJsonObject page = root[QStringLiteral("sheets")].toArray()[0].toObject()[QStringLiteral("chart")]
                                     .toObject()[QStringLiteral("page")].toObject();
        QCOMPARE(page[QStringLiteral("hidesWeekends")].toBool(), true);
        QCOMPARE(page[QStringLiteral("weekLabels")].toString(), QStringLiteral("number"));
        QCOMPARE(page[QStringLiteral("fiscalYearStartMonth")].toInt(), 7);
        const auto r = FileFormat::projectFromJson(root);
        QVERIFY(r.project);
        const PageSettings &read = r.project->activeChart().page;
        QVERIFY(read.hidesWeekends);
        QVERIFY(read.weekLabels == WeekLabels::Number);
        QCOMPARE(read.fiscalYearStartMonth, 7);

        ChartModel plain = ChartModel::makeNew(kMonday);
        plain.page.showsTitleBlock = true; // so the page is saved at all
        const QByteArray json = QJsonDocument(FileFormat::projectToJson(ChartProject::make(plain))).toJson();
        QVERIFY(!json.contains("hidesWeekends") && !json.contains("weekLabels") && !json.contains("fiscalYearStartMonth"));

        const PageSettings odd = PageSettings::fromJson(QJsonObject{{QStringLiteral("weekLabels"), QStringLiteral("roman")},
                                                                     {QStringLiteral("fiscalYearStartMonth"), 13}});
        QVERIFY(odd.weekLabels == WeekLabels::Date);
        QCOMPARE(odd.fiscalYearStartMonth, 1);
    }

    // The assistant's setPage sets all three, by number or by month's name, and says so.
    void assistantSetsTheTimeScale()
    {
        ChartModel m = ChartModel::makeNew(kMonday);
        const auto batch = AI::OperationBatch::fromJson(QJsonDocument::fromJson(kTimeScale).object());
        const auto r = AI::apply(batch.operations, m, AI::HandleTable(m));
        QVERIFY(r.chart.page.hidesWeekends);
        QVERIFY(r.chart.page.weekLabels == WeekLabels::Number);
        QCOMPARE(r.chart.page.fiscalYearStartMonth, 7);
        const QString snapshot = AI::ChartSnapshot::encode(r.chart).json;
        QVERIFY2(snapshot.contains(QStringLiteral("\"hideWeekends\":true")), qPrintable(snapshot));
        QVERIFY(snapshot.contains(QStringLiteral("\"weekLabels\":\"number\"")));
        QVERIFY(snapshot.contains(QStringLiteral("\"fiscalYearStart\":7")));
        const QStringList lines = AI::Describer::describe(batch.operations, m, AI::HandleTable(m));
        QCOMPARE(lines.first(), QStringLiteral("Hide weekends, label weeks by number, start the fiscal year in July"));

        const auto byName = AI::OperationBatch::fromJson(QJsonDocument::fromJson(kFiscalYearByName).object());
        QCOMPARE(AI::apply(byName.operations, m, AI::HandleTable(m)).chart.page.fiscalYearStartMonth, 10);

        const auto bad = AI::OperationBatch::fromJson(QJsonDocument::fromJson(
            R"({"summary":"x","operations":[{"op":"setPage","weekLabels":"roman","fiscalYearStart":13}]})").object());
        const auto refused = AI::apply(bad.operations, m, AI::HandleTable(m));
        const QString problems = refused.report.problems.join(QStringLiteral("; "));
        QVERIFY2(problems.contains(QStringLiteral("no weekLabels 'roman'")), qPrintable(problems));
        QVERIFY2(problems.contains(QStringLiteral("no fiscalYearStart '13'")), qPrintable(problems));
        QCOMPARE(refused.chart.page, m.page);
        QVERIFY(PromptBuilder::chartGuide().contains(QStringLiteral("hideWeekends folds Saturdays and Sundays")));
    }

    // Saved themes (v0.61). The Mac's SavedThemeTests pin the same cases.

    static ChartTheme presentationAdjusted()
    {
        ChartTheme t = *ChartTheme::builtIn(QStringLiteral("presentation"));
        t.textScale = 1.3;
        t.isModified = true;
        return t;
    }

    void themeFileRoundTrip()
    {
        QTemporaryDir dir;
        const QString path = dir.filePath(QStringLiteral("out.gantlett-theme"));
        const ChartTheme theme = presentationAdjusted();
        QVERIFY(ThemeLibrary::exportFile(theme, path));
        QFile f(path);
        QVERIFY(f.open(QIODevice::ReadOnly));
        auto back = ThemeLibrary::decode(f.readAll());
        QVERIFY(back);
        QVERIFY(back->savedID);
        back->savedID.reset();
        QCOMPARE(*back, theme);

        QString error;
        QVERIFY(!ThemeLibrary::decode(R"({"gantlettTheme":2,"theme":{}})", &error));
        QCOMPARE(error, QStringLiteral("This theme was saved by a newer version of Gantlett."));
        QVERIFY(!ThemeLibrary::decode(R"({"name":"x"})", &error));
        QCOMPARE(error, QStringLiteral("This isn't a Gantlett theme file."));
    }

    void themeLibrarySavesRenamesAndRemoves()
    {
        QTemporaryDir dir;
        ThemeLibrary library(dir.path());
        const auto acme = library.save(presentationAdjusted(), QStringLiteral("Acme house style"));
        QVERIFY(acme);
        QCOMPARE(library.themes().size(), 1);
        const ChartTheme first = library.themes().first();
        QCOMPARE(first.name, QStringLiteral("Acme house style"));
        QVERIFY(!first.isModified);
        QVERIFY(first.savedID);
        QCOMPARE(first.baseID, QStringLiteral("presentation"));
        QCOMPARE(first.textScale, 1.3);

        // The same name, in any case, replaces it and keeps its identity.
        const auto replaced = library.save(*ChartTheme::builtIn(QStringLiteral("blueprint")), QStringLiteral("ACME HOUSE STYLE"));
        QVERIFY(replaced);
        QCOMPARE(library.themes().size(), 1);
        QCOMPARE(library.themes().first().savedID, first.savedID);
        QCOMPARE(library.themes().first().baseID, QStringLiteral("blueprint"));
        QCOMPARE(library.themes().first().name, QStringLiteral("ACME HOUSE STYLE"));

        QString error;
        QVERIFY(!library.save(presentationAdjusted(), QStringLiteral("classic"), &error));
        QVERIFY(!error.isEmpty());
        QVERIFY(!library.save(presentationAdjusted(), QStringLiteral("  "), &error));

        const auto beta = library.save(presentationAdjusted(), QStringLiteral("Beta"));
        QVERIFY(beta);
        QStringList names;
        for (const ChartTheme &t : library.themes())
            names << t.name;
        QCOMPARE(names, (QStringList{QStringLiteral("ACME HOUSE STYLE"), QStringLiteral("Beta")}));
        QVERIFY(!library.rename(*beta->savedID, QStringLiteral("acme house style"), &error));
        QVERIFY(library.rename(*beta->savedID, QStringLiteral("Gamma")));
        QCOMPARE(library.theme(*beta->savedID)->name, QStringLiteral("Gamma"));
        QVERIFY(library.remove(*beta->savedID));
        QCOMPARE(library.themes().size(), 1);
    }

    void themeLibraryImports()
    {
        QTemporaryDir dir;
        ThemeLibrary library(dir.path());
        const auto acme = library.save(presentationAdjusted(), QStringLiteral("Acme house style"));
        QVERIFY(acme);
        const QString file = dir.filePath(QStringLiteral("acme.gantlett-theme.out"));
        QVERIFY(ThemeLibrary::exportFile(*acme, file));

        // An update to a saved theme, by its identity, replaces it.
        ChartTheme changed = *acme;
        changed.textScale = 1.6;
        QVERIFY(library.save(changed, QStringLiteral("Acme house style")));
        QCOMPARE(library.themes().first().textScale, 1.6);
        const auto imported = library.importFile(file);
        QVERIFY(imported);
        QCOMPARE(library.themes().size(), 1);
        QCOMPARE(library.themes().first().textScale, 1.3);
        QCOMPARE(library.themes().first().savedID, acme->savedID);

        // Another theme under a name already taken is added beside it.
        ChartTheme other = *acme;
        other.savedID = QUuid::createUuid();
        other.name = QStringLiteral("ACME HOUSE STYLE");
        const QString otherFile = dir.filePath(QStringLiteral("other.out"));
        QVERIFY(ThemeLibrary::exportFile(other, otherFile));
        const auto second = library.importFile(otherFile);
        QVERIFY(second);
        QCOMPARE(second->name, QStringLiteral("ACME HOUSE STYLE 2"));
        QCOMPARE(library.themes().size(), 2);

        // A built-in's name, with no identity, gains a number and an identity.
        ChartTheme classic = ChartTheme::classic();
        classic.savedID.reset();
        QFile f(dir.filePath(QStringLiteral("classic.out")));
        QVERIFY(f.open(QIODevice::WriteOnly));
        f.write(QJsonDocument(QJsonObject{{QStringLiteral("gantlettTheme"), 1}, {QStringLiteral("theme"), classic.toJson()}}).toJson());
        f.close();
        const auto third = library.importFile(f.fileName());
        QVERIFY(third);
        QCOMPARE(third->name, QStringLiteral("Classic 2"));
        QVERIFY(third->savedID);
        QCOMPARE(library.themes().size(), 3);

        QString error;
        QFile bad(dir.filePath(QStringLiteral("bad.out")));
        QVERIFY(bad.open(QIODevice::WriteOnly));
        bad.write(R"({"gantlettTheme":2,"theme":{}})");
        bad.close();
        QVERIFY(!library.importFile(bad.fileName(), &error));
        QCOMPARE(error, QStringLiteral("This theme was saved by a newer version of Gantlett."));
    }

    void chartKeepsItsSavedTheme()
    {
        QTemporaryDir dir;
        ThemeLibrary library(dir.path());
        const auto acme = library.save(presentationAdjusted(), QStringLiteral("Acme house style"));
        QVERIFY(acme);
        ChartModel m = ChartModel::makeNew(kMonday);
        m.applyTheme(*acme);
        QCOMPARE(m.theme.savedID, acme->savedID);
        QCOMPARE(m.theme.name, QStringLiteral("Acme house style"));
        const ChartProject project = ChartProject::make(m);
        const auto reopened = FileFormat::decode(FileFormat::encode(project), QStringLiteral("test.gantt"));
        QVERIFY(reopened.project);
        QCOMPARE(reopened.project->activeChart().theme.savedID, acme->savedID);
        QJsonObject json = ChartTheme::classic().toJson();
        QVERIFY(!json.contains(QStringLiteral("savedID")));
        QVERIFY(!ChartTheme::fromJson(json).savedID);
    }

    // The assistant reads and sets progress (v0.62): a task's is set and clamped, a summary's
    // is refused as derived, and the chart state gives each one above 0. The Mac's
    // assistantSetsProgress pins the same case.
    // Working days (v0.66): a task with resources counts its duration in working days, its
    // calendar span skipping days nobody on it works and the chart's holidays. The Mac's
    // WorkingDaysTests pin the same cases.
    void workingDaysForAllocatedTasks()
    {
        ChartModel m = ChartModel::makeNew(kMonday);
        m.items.clear();
        const QUuid ana = m.addResource(QStringLiteral("Ana"));
        GanttItem task = GanttItem::make(ItemKind::Task, kMonday.addDays(3), 0); // Thursday
        task.duration = 5;
        m.items = {task};
        Scheduler::normalize(m);
        QCOMPARE(m.find(task.id)->duration, 5);
        QVERIFY(!m.find(task.id)->workDays);

        m.allocate(ana, task.id);
        Scheduler::normalize(m);
        QCOMPARE(m.find(task.id)->workDays, std::optional<int>(5));
        QCOMPARE(m.find(task.id)->duration, 7); // Thu 24 to Wed 30 Sep
        QCOMPARE(m.find(task.id)->finish(), QDate(2026, 10, 1));

        m.setHolidays({{QDate(2026, 9, 28), QStringLiteral("Show day")}});
        Scheduler::normalize(m);
        QCOMPARE(m.find(task.id)->duration, 8);

        m.deallocate(ana, task.id);
        Scheduler::normalize(m);
        QCOMPARE(m.find(task.id)->duration, 8);
        QVERIFY(!m.find(task.id)->workDays);

        // A working-day task moved to a Monday, with no holiday in the way, spans its five days.
        m.setHolidays({});
        m.find(task.id)->duration = 5;
        m.allocate(ana, task.id);
        Scheduler::normalize(m);
        QCOMPARE(m.find(task.id)->duration, 7);
        m.find(task.id)->start = kMonday;
        Scheduler::normalize(m);
        QCOMPARE(m.find(task.id)->duration, 5);
        QCOMPARE(m.find(task.id)->workDays, std::optional<int>(5));
    }

    // A chart saved before working days: its allocated tasks are read as working days, and
    // what's linked after them moves.
    void workingDaysOnAnOlderChart()
    {
        ChartModel m = ChartModel::makeNew(kMonday);
        m.items.clear();
        const QUuid ana = m.addResource(QStringLiteral("Ana"));
        GanttItem task = GanttItem::make(ItemKind::Task, kMonday.addDays(3), 0);
        task.duration = 5;
        task.resourceIDs = {ana};
        GanttItem next = GanttItem::make(ItemKind::Task, QDate(2026, 9, 29), 1);
        next.duration = 2;
        m.items = {task, next};
        m.dependencies = {Dependency{QUuid::createUuid(), task.id, next.id, DependencyType::FinishToStart}};
        const QByteArray old = FileFormat::encode(ChartProject::make(m));
        QVERIFY(!old.contains("workDays"));
        auto loaded = FileFormat::decode(old, QStringLiteral("old.gantt"));
        QVERIFY(loaded.project);
        ChartModel reopened = loaded.project->sheets[0].chart;
        Scheduler::normalize(reopened); // as opening a file does
        QCOMPARE(reopened.find(task.id)->workDays, std::optional<int>(5));
        QCOMPARE(reopened.find(task.id)->duration, 7);
        QVERIFY(reopened.find(next.id)->start >= QDate(2026, 10, 1));
        // An item without resources writes no workDays.
        ChartModel plain = ChartModel::makeNew(kMonday);
        Scheduler::normalize(plain);
        QVERIFY(!FileFormat::encode(ChartProject::make(plain)).contains("workDays"));
    }

    // Holidays: an effort-driven span skips them, the graph asks nothing and offers nothing on
    // them, and levelling won't start a task on one. They round-trip in the file.
    void holidaysAreDaysNobodyWorks()
    {
        ChartModel m = ChartModel::makeNew(kMonday);
        m.items.clear();
        const QUuid ana = m.addResource(QStringLiteral("Ana"));
        GanttItem effort = GanttItem::make(ItemKind::Task, kMonday, 0);
        effort.allocatedHours = 40;
        effort.resourceIDs = {ana};
        m.items = {effort};
        m.setHolidays({{QDate(2026, 9, 23), QStringLiteral("Show day")}});
        Scheduler::normalize(m);
        QCOMPARE(m.find(effort.id)->duration, 8); // Mon 21 to Mon 28 Sep

        const auto usage = ResourceUtilization::compute(m, kMonday, 14);
        QCOMPARE(usage.days[2].total(), 0.0);
        QCOMPARE(usage.days[2].capacity, 0.0);
        QVERIFY(usage.days[1].total() > 0);

        const auto reopened = FileFormat::decode(FileFormat::encode(ChartProject::make(m)), QStringLiteral("test.gantt"));
        QVERIFY(reopened.project);
        QCOMPARE(reopened.project->sheets[0].chart.holidays, m.holidays);

        ChartModel level = ChartModel::makeNew(kMonday);
        level.items.clear();
        const QUuid ben = level.addResource(QStringLiteral("Ben"));
        GanttItem a = GanttItem::make(ItemKind::Task, kMonday, 0);
        a.duration = 1;
        a.resourceIDs = {ben};
        GanttItem b = GanttItem::make(ItemKind::Task, kMonday, 1);
        b.duration = 1;
        b.resourceIDs = {ben};
        level.items = {a, b};
        level.setHolidays({{QDate(2026, 9, 22), QStringLiteral("Show day")}});
        Scheduler::normalize(level);
        ResourceLeveling::level(level);
        Scheduler::normalize(level);
        const QDate first = std::min(level.find(a.id)->start, level.find(b.id)->start);
        const QDate second = std::max(level.find(a.id)->start, level.find(b.id)->start);
        QCOMPARE(first, kMonday);
        QCOMPARE(second, QDate(2026, 9, 23));
    }

    // The retrofit sample read as working days, measured through the chart state as
    // gantlett-mcp's read_chart gives it: the latest end (startDay + spanDays or durationDays)
    // and the working-day tasks' spans, the same figures the Mac's test pins.
    void workingDaysOnTheSample()
    {
        auto r = FileFormat::load(sample());
        QVERIFY(r.project);
        ChartModel m = r.project->sheets[0].chart;
        Scheduler::normalize(m); // as opening it does
        const QJsonObject state = QJsonDocument::fromJson(AI::ChartSnapshot::encode(m, 10'000'000, false).json.toUtf8()).object();
        double latest = 0, spans = 0;
        int workingDayTasks = 0;
        for (const QJsonValue &v : state.value(QStringLiteral("items")).toArray()) {
            const QJsonObject o = v.toObject();
            const double length = o.contains(QStringLiteral("spanDays")) ? o.value(QStringLiteral("spanDays")).toDouble()
                                                                          : o.value(QStringLiteral("durationDays")).toDouble();
            latest = std::max(latest, o.value(QStringLiteral("startDay")).toDouble() + length);
            if (o.contains(QStringLiteral("spanDays"))) {
                spans += o.value(QStringLiteral("spanDays")).toDouble();
                ++workingDayTasks;
            }
        }
        qInfo() << "latest end" << latest << "span sum" << spans << "working-day tasks" << workingDayTasks;
        QCOMPARE(workingDayTasks, 140);
        // v0.68: no working-day task starts on a day nobody on it works any more, so the
        // ones that began on a weekend start on the next working day (402 and 1373 before),
        // the same figures the Mac pins.
        QCOMPARE(latest, 413.0);
        QCOMPARE(spans, 1323.0);
    }

    void assistantSetsWorkingDaysAndHolidays()
    {
        ChartModel m = ChartModel::makeNew(kMonday);
        m.items.clear();
        const auto batch = AI::OperationBatch::fromJson(QJsonDocument::fromJson(kWorkingDays).object());
        const auto r = AI::apply(batch.operations, m, AI::HandleTable(m));
        const auto fitOut = std::find_if(r.chart.items.begin(), r.chart.items.end(),
                                         [](const GanttItem &it) { return it.name == QStringLiteral("Fit-out"); });
        QVERIFY(fitOut != r.chart.items.end());
        QCOMPARE(fitOut->workDays, std::optional<int>(5));
        QCOMPARE(fitOut->duration, 8);
        const QString snapshot = AI::ChartSnapshot::encode(r.chart).json;
        QVERIFY2(snapshot.contains(QStringLiteral("\"spanDays\":8")), qPrintable(snapshot));
        QVERIFY(snapshot.contains(QStringLiteral("\"durationDays\":5")));
        QVERIFY(snapshot.contains(QStringLiteral("\"holidays\":[{\"date\":\"2026-09-28\",\"name\":\"Show day\"}]")));

        const auto clear = AI::OperationBatch::fromJson(
            QJsonDocument::fromJson(R"({"operations":[{"op":"setHolidays","holidays":[]}]})").object());
        QVERIFY(AI::apply(clear.operations, r.chart, AI::HandleTable(r.chart)).chart.holidays.isEmpty());
        const auto bad = AI::OperationBatch::fromJson(QJsonDocument::fromJson(
            R"({"operations":[{"op":"setHolidays","holidays":[{"date":"Smarch 3","name":"No"},{"date":"2026-12-25","name":"Christmas Day"}]}]})").object());
        const auto badResult = AI::apply(bad.operations, m, AI::HandleTable(m));
        QCOMPARE(badResult.chart.holidays.size(), 1);
        QVERIFY2(badResult.report.problems.contains(
                     QStringLiteral("setHolidays: 'Smarch 3' isn't a yyyy-MM-dd date, so it was left out")),
                 qPrintable(badResult.report.problems.join(QStringLiteral("; "))));

        // durationDays on a working-day task sets its working days.
        const auto longer = AI::OperationBatch::fromJson(
            QJsonDocument::fromJson(R"({"operations":[{"op":"updateItem","ref":"Fit-out","durationDays":6}]})").object());
        const auto l = AI::apply(longer.operations, r.chart, AI::HandleTable(r.chart));
        const GanttItem *updated = l.chart.find(fitOut->id);
        QVERIFY(updated);
        QCOMPARE(updated->workDays, std::optional<int>(6));
        QCOMPARE(updated->duration, 9);
    }

    // A resource's leave (v0.67): a task counts a day only when one of its resources works it;
    // the graph asks nothing of a resource on leave; levelling doesn't start a task there.
    // v0.68: an object added without a drag (Insert menu, palette double-click) goes in the
    // row after the last one in use, from where the selected schedule item finishes or the
    // first weekday in view. The Mac pins the same cases.
    void insertionPointStepsDownTheChart()
    {
        ChartModel m = ChartModel::makeNew(kMonday);
        m.items.clear();
        using P = ChartModel::InsertionPoint;
        QCOMPARE(m.insertionPoint({}, 0), (P{0, 0}));
        GanttItem a = GanttItem::make(ItemKind::Task, kMonday.addDays(2), 0);
        a.duration = 5;
        GanttItem ms = GanttItem::make(ItemKind::Milestone, kMonday.addDays(10), 3);
        m.items = {a, ms};
        QCOMPARE(m.insertionPoint(a.id, 0), (P{7, 4}));
        QCOMPARE(m.insertionPoint(ms.id, 0), (P{10, 4}));
        QCOMPARE(m.insertionPoint({}, 5), (P{7, 4})); // Saturday 26 Sep -> Monday 28
        GanttItem box = GanttItem::make(ItemKind::Box, kMonday, 5);
        box.heightRows = 2;
        m.items.push_back(box);
        QCOMPARE(m.insertionPoint({}, 1), (P{1, 7}));
        // A task finishing on a Friday: the next object starts on the Monday.
        GanttItem week = GanttItem::make(ItemKind::Task, kMonday, 8);
        week.duration = 5;
        m.items.push_back(week);
        QCOMPARE(m.insertionPoint(week.id, 0), (P{7, 9}));
    }

    // v0.68: a working-day or effort-driven task never starts on a day nobody on it works.
    void workingDayTasksStartOnWorkingDays()
    {
        auto chartWithAna = [](ChartModel &m) {
            m = ChartModel::makeNew(kMonday);
            m.items.clear();
            return m.addResource(QStringLiteral("Ana"));
        };
        ChartModel m;
        QUuid ana = chartWithAna(m);
        GanttItem t = GanttItem::make(ItemKind::Task, kMonday.addDays(5), 0); // Saturday
        t.duration = 3;
        t.resourceIDs = {ana};
        GanttItem loose = GanttItem::make(ItemKind::Task, kMonday.addDays(5), 1);
        loose.duration = 3;
        m.items = {t, loose};
        Scheduler::normalize(m);
        QCOMPARE(kMonday.daysTo(m.find(t.id)->start), 7);
        QCOMPARE(m.find(t.id)->duration, 3);
        QCOMPARE(m.find(t.id)->workDays, std::optional<int>(3));
        QCOMPARE(kMonday.daysTo(m.find(loose.id)->start), 5); // nobody on it: left alone

        // A holiday on the Monday: the Tuesday.
        ana = chartWithAna(m);
        t.resourceIDs = {ana};
        m.items = {t};
        m.setHolidays({{kMonday.addDays(7), QStringLiteral("Show day")}});
        Scheduler::normalize(m);
        QCOMPARE(kMonday.daysTo(m.find(t.id)->start), 8);

        // Pushed onto a weekend by a link, it goes on to the Monday.
        ana = chartWithAna(m);
        GanttItem a = GanttItem::make(ItemKind::Task, kMonday.addDays(2), 0);
        a.duration = 3;
        a.resourceIDs = {ana};
        GanttItem b = GanttItem::make(ItemKind::Task, kMonday.addDays(5), 1);
        b.duration = 2;
        b.resourceIDs = {ana};
        m.items = {a, b};
        m.dependencies = {Dependency{QUuid::createUuid(), a.id, b.id, DependencyType::FinishToStart}};
        Scheduler::normalize(m);
        QCOMPARE(m.find(a.id)->finish(), kMonday.addDays(5));
        QCOMPARE(kMonday.daysTo(m.find(b.id)->start), 7);
    }

    // v0.68: a task counted in working days has its slack counted in working days, so the
    // weekend between a Friday finish and a Monday successor is no room to slip.
    void slackCountsWorkingDays()
    {
        for (const bool allocated : {true, false}) {
            ChartModel m = ChartModel::makeNew(kMonday);
            m.items.clear();
            const QUuid ana = m.addResource(QStringLiteral("Ana"));
            GanttItem a = GanttItem::make(ItemKind::Task, kMonday, 0);
            a.duration = 5;
            GanttItem b = GanttItem::make(ItemKind::Task, kMonday.addDays(7), 1);
            b.duration = 5;
            if (allocated)
                a.resourceIDs = b.resourceIDs = {ana};
            const QUuid link = QUuid::createUuid();
            m.items = {a, b};
            m.dependencies = {Dependency{link, a.id, b.id, DependencyType::FinishToStart}};
            Scheduler::normalize(m);
            const CriticalPathAnalysis cp = CriticalPathAnalysis::compute(m);
            QCOMPARE(cp.slack(a.id), std::optional<int>(allocated ? 0 : 2));
            QCOMPARE(cp.isCritical(a.id), allocated);
            QCOMPARE(cp.criticalDependencies.contains(link), allocated);
            QCOMPARE(cp.workingDaySlack.contains(a.id), allocated);
        }
    }

    // v0.68: a header period too narrow for its name isn't named, rather than cut off.
    void headerLeavesOutNamesTooNarrowForTheirCell()
    {
        QCOMPARE(TimeScale::estimatedLabelWidth(QStringLiteral("21 Sep")), 47.0);
        ChartModel m = ChartModel::makeNew(kMonday);
        m.items.clear();
        m.projectStart = QDate(2026, 9, 27); // a Sunday
        const ChartMetrics cm = ChartMetrics::forModel(m);
        QCOMPARE(cm.origin, QDate(2026, 9, 27));
        const auto labels = ChartRenderer::headerPeriodLabels(m, cm, 0, cm.width());
        QVERIFY(!labels.isEmpty());
        // The one day of the week of 21 Sep isn't named; the first name is 28 Sep's.
        QCOMPARE(labels.first().start, QDate(2026, 9, 28));

        // Zoomed out: whatever is named has room for its name.
        ChartModel wide = ChartModel::makeNew(QDate(2026, 9, 28));
        wide.items.clear();
        for (const double zoom : {6.0 / 36, 3.0 / 36, 1.0 / 36}) {
            wide.zoom = zoom;
            const ChartMetrics wm = ChartMetrics::forModel(wide);
            for (const ChartRenderer::HeaderLabel &l : ChartRenderer::headerPeriodLabels(wide, wm, 0, wm.width())) {
                const double cell = wm.xForDate(l.end) - std::max(wm.xForDate(l.start), wm.xForDate(wm.origin));
                QVERIFY2(cell >= TimeScale::estimatedLabelWidth(l.text), qPrintable(l.text));
            }
        }

        // The Mac's own case: fiscal July, zoomed to quarters. Q1 FY27's ten days on the page
        // are too narrow for its name. The port reaches Quarter resolution at a smaller day
        // width than the Mac (below 1 point rather than 5), so it's pinned at 0.9 here.
        ChartModel fiscal = ChartModel::makeNew(kMonday);
        fiscal.items.clear();
        fiscal.page.fiscalYearStartMonth = 7;
        fiscal.zoom = 0.9 / 36;
        fiscal.items = {GanttItem::make(ItemKind::Milestone, QDate(2027, 6, 30), 0)}; // a page reaching into Q1 FY28
        const ChartMetrics fm = ChartMetrics::forModel(fiscal);
        QStringList names;
        for (const ChartRenderer::HeaderLabel &l : ChartRenderer::headerPeriodLabels(fiscal, fm, 0, fm.width()))
            names << l.text;
        QCOMPARE(names.mid(0, 3), (QStringList{QStringLiteral("Q2 FY27"), QStringLiteral("Q3 FY27"), QStringLiteral("Q4 FY27")}));
    }

    // v0.68: a label above its shape never rises into the date header.
    void aboveLabelsStayBelowTheHeader()
    {
        ChartModel m = ChartModel::makeNew(kMonday);
        m.items.clear();
        GanttItem top = GanttItem::make(ItemKind::Summary, kMonday, 0);
        top.duration = 5;
        GanttItem lower = GanttItem::make(ItemKind::Milestone, kMonday.addDays(2), 3);
        m.items = {top, lower};
        const ChartMetrics cm = ChartMetrics::forModel(m);
        const auto placedTop = LabelPlacement::place(m, top, Geometry::frame(top, cm), cm.gridTop());
        QVERIFY(placedTop && placedTop->spot == LabelPlacement::Spot::Above);
        QVERIFY(placedTop->rect.top() >= cm.gridTop());
        QVERIFY(placedTop->rect.bottom() < Geometry::frame(top, cm).top()); // nor into its own shape (v0.72)
        const QRectF lowerFrame = Geometry::frame(lower, cm);
        const auto placedLower = LabelPlacement::place(m, lower, lowerFrame, cm.gridTop());
        QVERIFY(placedLower);
        QCOMPARE(placedLower->rect.top(), lowerFrame.top() - 19);
    }

    // v0.78: nor off the page's left edge, where an item on the first day would lose its
    // name's beginning.
    void labelsStayOnThePage()
    {
        ChartModel m = ChartModel::makeNew(kMonday);
        GanttItem first = GanttItem::make(ItemKind::Milestone, kMonday, 2);
        first.name = QStringLiteral("Programme kickoff and mobilisation");
        GanttItem before = GanttItem::make(ItemKind::Task, kMonday, 4);
        before.name = first.name;
        before.labelPosition = LabelPosition::Before;
        GanttItem later = before;
        later.id = QUuid::createUuid();
        later.start = kMonday.addDays(20);
        m.items = {first, before, later};
        for (bool column : {false, true}) {
            m.page.showsLabelColumn = column;
            if (column)
                m.items[0].labelPosition = LabelPosition::Inside; // drawn, rather than left to the column
            const ChartMetrics cm = ChartMetrics::forModel(m);
            const auto above = LabelPlacement::place(m, m.items[0], cm);
            QCOMPARE(above->spot, LabelPlacement::Spot::Above);
            QVERIFY(above->rect.left() >= cm.leadingWidth);
            QVERIFY(above->rect.width() >= LabelPlacement::textWidth(above->text, above->style));
            QCOMPARE(LabelPlacement::place(m, before, cm)->spot, LabelPlacement::Spot::Beside);
            QCOMPARE(LabelPlacement::place(m, later, cm)->spot, LabelPlacement::Spot::Before);
        }
    }

    // v0.78: time bars' labels keep clear of each other, of each other's lines, and of what's
    // in the top rows.
    void timeBarLabelsKeepClear()
    {
        ChartModel m = ChartModel::makeNew(kMonday);
        auto bar = [&](const QString &name, int day) {
            GanttItem it = GanttItem::make(ItemKind::TimeBar, kMonday.addDays(day), 0);
            it.name = name;
            m.items << it;
            return it;
        };
        const auto alone = bar(QStringLiteral("Freeze"), 10);
        {
            const ChartMetrics cm = ChartMetrics::forModel(m);
            const QRectF label = Geometry::labelRect(alone, cm), line = Geometry::frame(alone, cm);
            QCOMPARE(label.topLeft(), QPointF(line.right() + 3, cm.gridTop() + 2)); // where it always was
        }
        const auto a = bar(QStringLiteral("Year-end shutdown"), 30), b = bar(QStringLiteral("End Q2 (31 Dec)"), 31),
                   c = bar(QStringLiteral("Board meeting"), 32);
        GanttItem title = GanttItem::make(ItemKind::TextBox, kMonday.addDays(8), 0);
        title.widthPoints = 300;
        m.items << title;
        const ChartMetrics cm = ChartMetrics::forModel(m);
        const QList<QUuid> ids{alone.id, a.id, b.id, c.id};
        for (const QUuid &id : ids) {
            const QRectF r = Geometry::labelRect(*m.find(id), cm);
            QVERIFY(r.top() >= cm.gridTop() && r.left() >= 0);
            QVERIFY(!r.intersects(Geometry::frame(title, cm)));
            for (const QUuid &other : ids) {
                // The middle one is hemmed in by both its neighbours' lines, so has to cross one.
                QVERIFY(id == b.id || !r.intersects(Geometry::frame(*m.find(other), cm)));
                QVERIFY(other == id || !r.intersects(Geometry::labelRect(*m.find(other), cm)));
            }
            // Wherever it went, it's in the picture.
            QVERIFY(ChartPicture::drawnBounds(m, cm, *m.find(id)).contains(r));
        }
        // With every row by its line taken, it goes where it covers least, not over the title.
        ChartModel full = m;
        for (int row = 1; row < 12; ++row) {
            GanttItem t = GanttItem::make(ItemKind::Task, kMonday, row);
            t.duration = 50;
            t.labelPosition = LabelPosition::Inside;
            full.items << t;
        }
        full.rowScale = 0.5; // too little between the bars for a line of text
        const ChartMetrics packed = ChartMetrics::forModel(full);
        QVERIFY(!Geometry::labelRect(alone, packed).intersects(Geometry::frame(title, packed)));
        // The first of a crowded pair takes the free side of its line.
        QVERIFY(Geometry::labelRect(a, cm).right() < Geometry::frame(a, cm).left());
    }

    // v0.78: links between the same two objects, as seen, are one line.
    void linksIntoACollapsedGroupMerge()
    {
        ChartModel m = ChartModel::makeNew(kMonday);
        m.items.clear();
        const auto s = summary(m, 1), a = child(m, s, 0, 3, 2), b = child(m, s, 3, 4, 3);
        const auto x = task(m, 10, 2, 5), y = task(m, 14, 2, 6);
        link(m, b.id, x.id); // leaves last, so it stands for both
        link(m, a.id, x.id);
        link(m, a.id, y.id);
        link(m, x.id, y.id);
        Scheduler::normalize(m);
        auto shown = [&] {
            const Folding f = Folding::compute(m);
            QList<int> out;
            for (int i = 0; i < m.dependencies.size(); ++i)
                if (f.showsLink(m.dependencies[i]))
                    out << i;
            return out;
        };
        QCOMPARE(shown(), (QList<int>{0, 1, 2, 3}));
        Ops::setCollapsed(m, {s.id}, true);
        QCOMPARE(shown(), (QList<int>{0, 2, 3}));
        QCOMPARE(Folding::compute(m).mergedInto.value(m.dependencies[0].id), QList<QUuid>{m.dependencies[1].id});
        QCOMPARE(m.dependencies.size(), 4);
        // Two links between objects both in view are each their own.
        Dependency second = m.dependencies[3];
        second.id = QUuid::createUuid();
        second.type = DependencyType::FinishToFinish;
        m.dependencies << second;
        QCOMPARE(shown(), (QList<int>{0, 2, 3, 4}));
    }

    // v0.68: a connection dropped anywhere on a milestone takes its start; only its finish
    // handle picks its finish. A bar keeps nearer-end.
    void connectDropOnAMilestoneTakesItsStart()
    {
        ChartModel m = ChartModel::makeNew(kMonday);
        m.items.clear();
        GanttItem ms = GanttItem::make(ItemKind::Milestone, kMonday.addDays(3), 0);
        GanttItem task = GanttItem::make(ItemKind::Task, kMonday, 1);
        task.duration = 6;
        m.items = {ms, task};
        const ChartMetrics cm = ChartMetrics::forModel(m);
        const QRectF mf = Geometry::frame(ms, cm);
        QVERIFY(!Geometry::connectDropsOnFinish(ms, cm, mf.center()));
        QVERIFY(!Geometry::connectDropsOnFinish(ms, cm, QPointF(mf.right() - 1, mf.center().y())));
        QVERIFY(Geometry::connectDropsOnFinish(ms, cm, QPointF(mf.right() + 8, mf.center().y())));
        const QRectF tf = Geometry::frame(task, cm);
        QVERIFY(!Geometry::connectDropsOnFinish(task, cm, QPointF(tf.left() + tf.width() / 6, tf.center().y())));
        QVERIFY(Geometry::connectDropsOnFinish(task, cm, QPointF(tf.right() - tf.width() / 6, tf.center().y())));
    }

    // v0.68: the review's possessive is typographic, as on the Mac.
    void reviewUsesATypographicApostrophe()
    {
        ChartModel m = ChartModel::makeNew(kMonday);
        m.items.clear();
        GanttItem launch = GanttItem::make(ItemKind::Milestone, kMonday.addDays(3), 0);
        launch.name = QStringLiteral("Launch");
        launch.labelPosition = LabelPosition::Beside;
        GanttItem interviews = GanttItem::make(ItemKind::Task, kMonday.addDays(4), 0);
        interviews.name = QStringLiteral("Interviews");
        interviews.duration = 5;
        m.items = {launch, interviews};
        const DesignReview::Review r = DesignReview::review(m);
        QStringList details;
        for (const auto &f : r.findings)
            details << f.detail;
        QVERIFY2(details.contains(QStringLiteral("“Launch”’s label runs into “Interviews”")),
                 qPrintable(details.join(QStringLiteral(" | "))));
    }

    void resourceLeave()
    {
        ChartModel m = ChartModel::makeNew(kMonday);
        m.items.clear();
        const auto batch = AI::OperationBatch::fromJson(QJsonDocument::fromJson(kLeave).object());
        auto r = AI::apply(batch.operations, m, AI::HandleTable(m));
        QVERIFY2(r.report.problems.isEmpty(), qPrintable(r.report.problems.join(QStringLiteral("; "))));
        const auto fitOutIt = std::find_if(r.chart.items.begin(), r.chart.items.end(),
                                           [](const GanttItem &it) { return it.name == QStringLiteral("Fit-out"); });
        QVERIFY(fitOutIt != r.chart.items.end());
        const QUuid fitOut = fitOutIt->id;
        QCOMPARE(fitOutIt->workDays, std::optional<int>(5));
        QCOMPARE(fitOutIt->duration, 9); // Thu 24, Fri 25, Wed 30, Thu 1, Fri 2 Oct
        QCOMPARE(fitOutIt->finish(), QDate(2026, 10, 3));
        const QString snapshot = AI::ChartSnapshot::encode(r.chart).json;
        QVERIFY2(snapshot.contains(QStringLiteral("\"leave\":[{\"from\":\"2026-09-28\",\"note\":\"Conference\",\"to\":\"2026-09-29\"}]"))
                     || snapshot.contains(QStringLiteral("\"leave\":[{\"from\":\"2026-09-28\",\"to\":\"2026-09-29\",\"note\":\"Conference\"}]")),
                 qPrintable(snapshot));

        // Clearing it hands the task back its seven days.
        const auto clear = AI::OperationBatch::fromJson(
            QJsonDocument::fromJson(R"({"operations":[{"op":"updateResource","ref":"Ana","leave":[]}]})").object());
        const auto cleared = AI::apply(clear.operations, r.chart, AI::HandleTable(r.chart));
        QVERIFY(cleared.chart.resources[0].leave.isEmpty());
        QCOMPARE(cleared.chart.find(fitOut)->duration, 7);

        // A bad date leaves its period out; a back-to-front one is turned round.
        const auto mixed = AI::OperationBatch::fromJson(QJsonDocument::fromJson(
            R"({"operations":[{"op":"updateResource","ref":"Ana","leave":[{"from":"Smarch 3","to":"2026-10-09"},{"from":"2026-10-09","to":"2026-10-05","note":"Back to front"}]}]})").object());
        const auto m2 = AI::apply(mixed.operations, r.chart, AI::HandleTable(r.chart));
        QVERIFY2(m2.report.problems.contains(QStringLiteral("leave: 'Smarch 3' isn't a yyyy-MM-dd date, so that period was left out")),
                 qPrintable(m2.report.problems.join(QStringLiteral("; "))));
        QCOMPARE(m2.chart.resources[0].leave.size(), 1);
        QCOMPARE(m2.chart.resources[0].leave[0].from, QDate(2026, 10, 5));
        QCOMPARE(m2.chart.resources[0].leave[0].to, QDate(2026, 10, 9));

        // With Ben working, Ana's leave doesn't stretch a task they share.
        ChartModel two = r.chart;
        const QUuid ben = two.addResource(QStringLiteral("Ben"));
        two.allocate(ben, fitOut);
        Scheduler::normalize(two);
        QCOMPARE(two.find(fitOut)->duration, 7);

        // The graph asks nothing of Ana on her leave and offers nothing from her.
        const auto usage = ResourceUtilization::compute(r.chart, kMonday, 14);
        QCOMPARE(usage.days[7].total(), 0.0);
        QCOMPARE(usage.days[7].capacity, 0.0);
        QCOMPARE(usage.days[9].total(), 8.0);

        // The file keeps it; a resource without leave writes no key.
        const QByteArray saved = FileFormat::encode(ChartProject::make(r.chart));
        const auto reopened = FileFormat::decode(saved, QStringLiteral("test.gantt"));
        QVERIFY(reopened.project);
        QCOMPARE(reopened.project->sheets[0].chart.resources[0].leave, r.chart.resources[0].leave);
        QVERIFY(!FileFormat::encode(ChartProject::make(cleared.chart)).contains("\"leave\""));

        // Levelling doesn't start a task on a day nobody on it works.
        ChartModel level = ChartModel::makeNew(kMonday);
        level.items.clear();
        const QUuid ana = level.addResource(QStringLiteral("Ana"));
        level.findResource(ana)->setLeave({{QDate(2026, 9, 22), QDate(2026, 9, 22), QString()}});
        GanttItem a = GanttItem::make(ItemKind::Task, kMonday, 0);
        a.duration = 1;
        a.resourceIDs = {ana};
        GanttItem b = GanttItem::make(ItemKind::Task, kMonday, 1);
        b.duration = 1;
        b.resourceIDs = {ana};
        level.items = {a, b};
        Scheduler::normalize(level);
        ResourceLeveling::level(level);
        Scheduler::normalize(level);
        QCOMPARE(std::max(level.find(a.id)->start, level.find(b.id)->start), QDate(2026, 9, 23));
    }

    void assistantSetsProgress()
    {
        ChartModel m = ChartModel::makeNew(kMonday);
        m.items.clear();
        auto make = [&](ItemKind kind, const QString &name, int row, int duration) {
            GanttItem it = GanttItem::make(kind, kMonday, row);
            it.name = name;
            it.duration = duration;
            return it;
        };
        const GanttItem build = make(ItemKind::Task, QStringLiteral("Build"), 0, 5);
        const GanttItem phase = make(ItemKind::Summary, QStringLiteral("Phase"), 1, 4);
        GanttItem child = make(ItemKind::Task, QStringLiteral("Child"), 2, 4);
        child.parent = phase.id;
        m.items = {build, phase, child};
        QVERIFY(!AI::ChartSnapshot::encode(m).json.contains(QStringLiteral("percentComplete")));

        const auto batch = AI::OperationBatch::fromJson(QJsonDocument::fromJson(kProgress).object());
        const auto r = AI::apply(batch.operations, m, AI::HandleTable(m));
        QCOMPARE(r.chart.find(build.id)->percentComplete, 0.6);
        const auto docs = std::find_if(r.chart.items.begin(), r.chart.items.end(),
                                       [](const GanttItem &it) { return it.name == QStringLiteral("Docs"); });
        QVERIFY(docs != r.chart.items.end());
        QCOMPARE(docs->percentComplete, 1.0);
        QVERIFY(r.chart.find(phase.id)->percentComplete != 0.4);
        QVERIFY2(r.report.problems.contains(
                     QStringLiteral("percentComplete: \u201CPhase\u201D is a summary, whose progress comes from its children")),
                 qPrintable(r.report.problems.join(QStringLiteral("; "))));
        const QString snapshot = AI::ChartSnapshot::encode(r.chart).json;
        QVERIFY2(snapshot.contains(QStringLiteral("\"percentComplete\":60")), qPrintable(snapshot));
        QVERIFY(snapshot.contains(QStringLiteral("\"percentComplete\":100")));
    }

    // Lock (v0.64): the assistant locks a new box and an existing task, the chart state says
    // so, and the file keeps it, writing nothing for an unlocked item. The Mac's
    // assistantLocksObjects pins the same case.
    void assistantLocksObjects()
    {
        ChartModel m = ChartModel::makeNew(kMonday);
        m.items.clear();
        GanttItem build = GanttItem::make(ItemKind::Task, kMonday, 0);
        build.name = QStringLiteral("Build");
        build.duration = 5;
        m.items = {build};
        const auto batch = AI::OperationBatch::fromJson(QJsonDocument::fromJson(kLock).object());
        const auto r = AI::apply(batch.operations, m, AI::HandleTable(m));
        QVERIFY(r.chart.find(build.id)->isLocked);
        const auto frame = std::find_if(r.chart.items.begin(), r.chart.items.end(),
                                        [](const GanttItem &it) { return it.name == QStringLiteral("Frame"); });
        QVERIFY(frame != r.chart.items.end());
        QVERIFY(frame->isLocked);
        const QString snapshot = AI::ChartSnapshot::encode(r.chart).json;
        QCOMPARE(snapshot.count(QStringLiteral("\"locked\":true")), 2);
        QVERIFY(!AI::ChartSnapshot::encode(m).json.contains(QStringLiteral("locked")));

        const auto reopened = FileFormat::decode(FileFormat::encode(ChartProject::make(r.chart)), QStringLiteral("test.gantt"));
        QVERIFY(reopened.project);
        QVERIFY(reopened.project->activeChart().find(build.id)->isLocked);
        const QByteArray plain = FileFormat::encode(ChartProject::make(m));
        QVERIFY(!plain.contains("\"locked\""));
        // The clipboard's item JSON carries it too, so a copy of a locked object is locked.
        QVERIFY(FileFormat::Legacy::itemFromJson(FileFormat::Legacy::itemToJson(*frame))->isLocked);
    }

    // The label column's width set by hand (v0.64): the assistant sets it, it's clamped to
    // 80...480, 0 returns it to automatic, and the file and chart state carry it. The Mac's
    // labelColumnWidthIsSetByHand pins the same case.
    void labelColumnWidthIsSetByHand()
    {
        ChartModel m = ChartModel::makeNew(kMonday);
        m.items.clear();
        GanttItem build = GanttItem::make(ItemKind::Task, kMonday, 0);
        build.name = QStringLiteral("Build");
        build.duration = 5;
        m.items = {build};
        const auto batch = AI::OperationBatch::fromJson(QJsonDocument::fromJson(kLabelColumnWidth).object());
        auto r = AI::apply(batch.operations, m, AI::HandleTable(m));
        QCOMPARE(r.chart.page.labelColumnWidth, std::optional<double>(150));
        const auto layout = LabelColumn::layout(r.chart, ChartMetrics::forModel(r.chart));
        QVERIFY(layout);
        QCOMPARE(layout->columns.first().width, 150.0);
        QVERIFY(AI::ChartSnapshot::encode(r.chart).json.contains(QStringLiteral("\"labelColumnWidth\":150")));
        const auto reopened = FileFormat::decode(FileFormat::encode(ChartProject::make(r.chart)), QStringLiteral("test.gantt"));
        QVERIFY(reopened.project);
        QCOMPARE(reopened.project->activeChart().page.labelColumnWidth, std::optional<double>(150));

        auto setWidth = [](ChartModel chart, double width) {
            const QString json = QStringLiteral(R"({"operations":[{"op":"setPage","labelColumnWidth":%1}]})").arg(width);
            const auto b = AI::OperationBatch::fromJson(QJsonDocument::fromJson(json.toUtf8()).object());
            return AI::apply(b.operations, chart, AI::HandleTable(chart)).chart.page.labelColumnWidth;
        };
        QCOMPARE(setWidth(r.chart, 1000), std::optional<double>(480));
        QCOMPARE(setWidth(r.chart, 20), std::optional<double>(80));
        QCOMPARE(setWidth(r.chart, 0), std::optional<double>());
        QVERIFY(!PageSettings().toJson().contains(QStringLiteral("labelColumnWidth")));
    }

    // A saved theme that has changed since a chart chose it is offered as an update (v0.64):
    // only the look counts, not the name, and an adjusted copy is offered it too. The Mac's
    // savedThemeUpdates pins the same cases.
    void savedThemeUpdates()
    {
        QTemporaryDir dir;
        ThemeLibrary library(dir.path());
        const auto acme = library.save(presentationAdjusted(), QStringLiteral("Acme house style"));
        QVERIFY(acme);
        ChartTheme chart = *acme;
        QVERIFY(!savedThemeUpdate(chart, library.themes()));

        ChartTheme changed = *acme;
        changed.textScale = 1.6;
        QVERIFY(library.save(changed, QStringLiteral("Acme house style")));
        const auto update = savedThemeUpdate(chart, library.themes());
        QVERIFY(update);
        QCOMPARE(update->textScale, 1.6);

        QVERIFY(library.save(chart, QStringLiteral("Acme house style"))); // back as it was
        ChartTheme adjusted = chart;
        adjusted.isModified = true;
        adjusted.textScale = 0.9;
        const auto offered = savedThemeUpdate(adjusted, library.themes());
        QVERIFY(offered);
        QCOMPARE(offered->textScale, 1.3);

        QVERIFY(library.rename(*acme->savedID, QStringLiteral("Acme")));
        QVERIFY(!savedThemeUpdate(chart, library.themes()));
        QVERIFY(!savedThemeUpdate(ChartTheme::classic(), library.themes()));
    }

    // At midnight an open chart coloured by status is re-evaluated for the new day (v0.64):
    // not an undo step, marking the document edited only when a colour changed. The timer
    // waits until a second past midnight.
    void statusIsReevaluatedAtMidnight()
    {
        QCOMPARE(ColorRules::msUntilNextMidnight(QDateTime(QDate(2026, 9, 21), QTime(23, 59, 30))), qint64(31000));

        const QDate today = QDate::currentDate();
        ChartModel m = ChartModel::makeNew(today);
        m.items.clear();
        GanttItem task = GanttItem::make(ItemKind::Task, today.addDays(1), 0);
        task.duration = 5;
        m.items = {task};
        m.setColorRule(ColorRule{ColorRule::Kind::Status, {}});
        const QColor notStarted = m.find(task.id)->color;
        ChartModel later = m;
        later.resolveThemeColors(today.addDays(3)); // started, nothing done: behind
        QVERIFY(later.find(task.id)->color != notStarted);

        Document doc(ChartProject::make(m));
        QVERIFY(!doc.isModified());
        QVERIFY(!doc.refreshForToday(today)); // same day: nothing changes
        QVERIFY(!doc.isModified());
        QVERIFY(doc.refreshForToday(today.addDays(3)));
        QCOMPARE(doc.model().find(task.id)->color, later.find(task.id)->color);
        QVERIFY(doc.isModified());
        QCOMPARE(doc.undoStack()->count(), 0);
        doc.markSaved();
        QVERIFY(!doc.isModified());
    }

    void assistantChoosesASavedTheme()
    {
        QTemporaryDir dir;
        ThemeLibrary library(dir.path());
        const auto acme = library.save(presentationAdjusted(), QStringLiteral("Acme house style"));
        QVERIFY(acme);
        const QVector<ChartTheme> saved = library.themes();
        ChartModel m = ChartModel::makeNew(kMonday);
        const auto batch = AI::OperationBatch::fromJson(QJsonDocument::fromJson(kSavedTheme).object());
        const auto r = AI::apply(batch.operations, m, AI::HandleTable(m), saved);
        QCOMPARE(r.report.applied, 1);
        QCOMPARE(r.chart.theme.name, QStringLiteral("Acme house style"));
        QCOMPARE(r.chart.theme.savedID, acme->savedID);
        const QString snapshot = AI::ChartSnapshot::encode(r.chart, AI::ChartSnapshot::kMaxEncodedLength, true, saved).json;
        QVERIFY2(snapshot.contains(QStringLiteral("\"savedThemes\":[\"Acme house style\"]")), qPrintable(snapshot));
        QVERIFY(!AI::ChartSnapshot::encode(r.chart).json.contains(QStringLiteral("savedThemes")));

        // Without it, the name is unknown, and the themes listed are the built-ins alone.
        const auto refused = AI::apply(batch.operations, m, AI::HandleTable(m));
        QCOMPARE(refused.report.applied, 0);
        const QString problems = refused.report.problems.join(QStringLiteral("; "));
        QVERIFY2(problems.contains(QStringLiteral("Colour-blind Safe")), qPrintable(problems));
        QVERIFY(!problems.contains(QStringLiteral("Acme house style")));
        const auto unknown = AI::OperationBatch::fromJson(QJsonDocument::fromJson(
            R"({"summary":"x","operations":[{"op":"setTheme","theme":"Zebra"}]})").object());
        QVERIFY(AI::apply(unknown.operations, m, AI::HandleTable(m), saved).report.problems.join(QString()).contains(
            QStringLiteral("Acme house style")));

        // A saved name that reads like a built-in's letters is the saved one.
        const auto classic2 = library.save(ChartTheme::classic(), QStringLiteral("Classic 2"));
        QVERIFY(classic2);
        const auto byNumber = AI::OperationBatch::fromJson(QJsonDocument::fromJson(
            R"({"summary":"x","operations":[{"op":"setTheme","theme":"Classic 2"}]})").object());
        const auto chosen = AI::apply(byNumber.operations, m, AI::HandleTable(m), library.themes());
        QCOMPARE(chosen.chart.theme.savedID, classic2->savedID);

        QVERIFY(PromptBuilder::chartGuide().contains(QStringLiteral("A saved theme, listed under savedThemes")));
    }

    // Recurring tasks (docs/spec/recurring.md): the Mac's RecurrenceTests, case for case, from
    // Monday 21 September 2026.

    void repeatsFall_data()
    {
        QTest::addColumn<QString>("rule");
        QTest::addColumn<int>("from");
        QTest::addColumn<int>("length");
        QTest::addColumn<QDate>("holiday");
        QTest::addColumn<QList<int>>("starts");
        auto add = [](const char *name, const char *rule, int from, const QList<int> &starts, int length = 1, const QDate &holiday = {}) {
            QTest::newRow(name) << QString::fromLatin1(rule) << from << length << holiday << starts;
        };
        add("daily skips the weekend", "every day until 2026-10-02", 0, {0, 1, 2, 3, 4, 7, 8, 9, 10, 11});
        add("off a holiday, and not the ones after", "every week for 4 times", 0, {0, 8, 14, 21}, 1, QDate(2026, 9, 28));
        add("the last day counts", "every 2 weeks until 2026-10-19", 0, {0, 14, 28});
        add("chosen on a day off", "weekly for 3 times", 5, {5, 12, 19}); // Saturdays
        // 21 October, then Saturday 21 November on the Monday, then 21 December.
        add("monthly by date", "every month for 4 times", 0, {0, 30, 63, 91});
        // The 31st: a Sunday held on 1 February, the last of February held on 1 March, then 31 March.
        add("monthly on the 31st", "every month for 4 times", 101, {101, 133, 161, 191});
        add("third Mondays", "every month by weekday for 3 times", 0, {0, 28, 56});
        add("last Wednesdays", "every month by weekday for 4 times", 9, {9, 37, 65, 100});
        add("overlapping left out", "every day for 3 times", 0, {0, 2, 4}, 2);
        add("ending before the first", "every week until 2026-01-01", 0, {0});
    }
    void repeatsFall()
    {
        QFETCH(QString, rule);
        QFETCH(int, from);
        QFETCH(int, length);
        QFETCH(QDate, holiday);
        QFETCH(QList<int>, starts);
        const GanttItem task = deadlineItem(from, length);
        ChartModel m = deadlineChart({task});
        if (holiday.isValid())
            m.holidays = {Holiday{holiday, {}}};
        const auto read = Recurrence::fromText(rule);
        QVERIFY(read);
        m.setRecurrence(task.id, read);
        QCOMPARE(repeatStarts(m, task.id), starts);
    }

    void repeatsStopAtTheLimit()
    {
        const GanttItem task = deadlineItem(0, 1);
        ChartModel m = deadlineChart({task});
        m.setRecurrence(task.id, Recurrence::fromText(QStringLiteral("every day for 500 times")));
        QCOMPARE(m.occurrences(*m.find(task.id)).size(), 500);
    }

    void repeatsFollowPeoplesDays()
    {
        const GanttItem task = deadlineItem(2, 2); // Wednesday and Thursday
        ChartModel m = deadlineChart({task});
        const QUuid person = m.addResource(QStringLiteral("Ana"));
        m.resources[0].workCalendar = WorkCalendar::fourDay(); // Monday to Thursday
        m.resources[0].leave = {LeavePeriod{QDate(2026, 9, 30), QDate(2026, 9, 30), {}}};
        m.allocate(person, task.id);
        m.setRecurrence(task.id, Recurrence::make(Recurrence::Unit::Weeks, Recurrence::End::after(3)));
        Scheduler::normalize(m);
        QCOMPARE(repeatStarts(m, task.id), (QList<int>{2, 10, 16})); // past the day's leave
        QList<int> lengths;
        for (const GanttItem &it : m.occurrences(*m.find(task.id)))
            lengths << it.duration;
        QCOMPARE(lengths, (QList<int>{2, 5, 2})); // Thursday, then the Monday
    }

    void repeatsAreHeldByASummaryAndThePage()
    {
        const GanttItem task = deadlineItem(0, 1, 1), other = deadlineItem(0, 1, 2);
        ChartModel m = deadlineChart({task, other});
        const QUuid summary = Ops::group(m, {task.id, other.id});
        m.setRecurrence(task.id, Recurrence::make(Recurrence::Unit::Weeks, Recurrence::End::after(20)));
        Scheduler::normalize(m);
        QCOMPARE(m.find(summary)->start, kMonday);
        QCOMPARE(m.find(summary)->finish(), kMonday.addDays(134));
        const ChartMetrics cm = ChartMetrics::forModel(m);
        QVERIFY(cm.origin.addDays(cm.dayCount) > kMonday.addDays(134));
        QVERIFY(ChartPicture::contentRect(m, cm, {task.id}).right() >= cm.xForDate(kMonday.addDays(134)));
        QCOMPARE(PlanSummary::compute(m).lastDay, std::optional<int>(133));
    }

    void repeatsEachAskForTheirPeople()
    {
        const GanttItem meeting = deadlineItem(0, 1), work = deadlineItem(7, 1, 1);
        ChartModel m = deadlineChart({meeting, work});
        const QUuid person = m.addResource(QStringLiteral("Ana"));
        for (const QUuid &id : {meeting.id, work.id})
            m.allocate(person, id);
        m.setRecurrence(meeting.id, Recurrence::make(Recurrence::Unit::Weeks, Recurrence::End::after(3)));
        Scheduler::normalize(m);
        const auto use = ResourceUtilization::compute(m, kMonday, 20, ResourceGraphUnit::HoursPerDay);
        QList<int> busy;
        for (int day = 0; day < use.days.size(); ++day)
            if (use.days[day].total() > 0)
                busy << day;
        QCOMPARE(busy, (QList<int>{0, 7, 14}));
        QCOMPARE(use.days[7].total(), 16.0);
        // Levelling moves the work, never the meeting.
        ResourceLeveling::level(m);
        QCOMPARE(m.find(meeting.id)->start, kMonday);
        QCOMPARE(m.find(work.id)->start, kMonday.addDays(8));
    }

    void repeatsMissADeadlineByTheLast()
    {
        const GanttItem task = deadlineItem(0, 1), longTask = deadlineItem(0, 60, 1);
        ChartModel m = deadlineChart({task, longTask});
        m.setRecurrence(task.id, Recurrence::make(Recurrence::Unit::Weeks, Recurrence::End::after(3)));
        Deadlines::set(m, task.id, QDate(2026, 10, 2));
        QCOMPARE(Deadlines::status(m, *m.find(task.id))->daysPast, 3); // Monday 5 October
        const auto path = CriticalPathAnalysis::compute(m);
        QCOMPARE(path.slack(task.id), std::optional<int>(-3));
        QCOMPARE(path.slack(longTask.id), std::optional<int>(0));
    }

    void repeatsDoNotDriveThePlansFinish()
    {
        const GanttItem task = deadlineItem(0, 5), meeting = deadlineItem(0, 1, 1);
        ChartModel m = deadlineChart({task, meeting});
        m.setRecurrence(meeting.id, Recurrence::make(Recurrence::Unit::Weeks, Recurrence::End::after(30)));
        const auto path = CriticalPathAnalysis::compute(m);
        QCOMPARE(path.finish, kMonday.addDays(5));
        QVERIFY(path.isCritical(task.id) && !path.isCritical(meeting.id));
    }

    void repeatsShareTheirProgress()
    {
        const GanttItem task = deadlineItem(0, 1), other = deadlineItem(0, 4, 1);
        ChartModel m = deadlineChart({task, other});
        m.setRecurrence(task.id, Recurrence::make(Recurrence::Unit::Weeks, Recurrence::End::after(4)));
        m.find(task.id)->percentComplete = 0.625;
        QList<double> done;
        for (const GanttItem &it : m.occurrences(*m.find(task.id)))
            done << it.percentComplete;
        QCOMPARE(done, (QList<double>{1, 1, 0.5, 0}));
        // Four days' work against four.
        const QUuid summary = Ops::group(m, {task.id, other.id});
        Scheduler::normalize(m);
        QCOMPARE(m.find(summary)->percentComplete, 0.3125);
        QVERIFY(ColorRules::status(m, *m.find(task.id), kMonday.addDays(10)) == ItemStatus::OnTrack);
        QVERIFY(ColorRules::status(m, *m.find(task.id), kMonday.addDays(16)) == ItemStatus::Behind);
    }

    void repeatsAreAllDrawn()
    {
        const GanttItem task = deadlineItem(0, 1);
        ChartModel m = deadlineChart({task});
        GanttItem &it = m.items[0];
        it.name = QStringLiteral("Steering meeting");
        it.color = QColor(200, 30, 90);
        m.setRecurrence(task.id, Recurrence::make(Recurrence::Unit::Weeks, Recurrence::End::after(4)));
        const ChartMetrics cm = ChartMetrics::forModel(m);
        const auto later = Geometry::laterOccurrences(m, m.items[0], cm);
        QCOMPARE(later.size(), 3);
        for (int i = 0; i < 3; ++i)
            QCOMPARE(later[i].rect.left(), cm.xForDate(kMonday.addDays(7 * (i + 1))));

        // The same shape and fill at each, and nothing on the day after.
        RenderOptions opt;
        const QImage picture = ClipboardExport::renderImage(m, cm, QRectF(0, 0, cm.width(), cm.height()), opt, 1.0);
        const QRectF first = Geometry::frame(m.items[0], cm);
        const QColor fill = picture.pixelColor(first.center().toPoint());
        for (const auto &o : later) {
            QCOMPARE(picture.pixelColor(o.rect.center().toPoint()), fill);
            QVERIFY(picture.pixelColor((o.rect.center() + QPointF(cm.dayWidth, 0)).toPoint()) != fill);
        }

        // PowerPoint's slide has a shape for each.
        QSet<QString> places;
        const SlideXml slide(m);
        for (const QDomElement &shape : slide.all(QStringLiteral("p:sp")))
            if (SlideXml::properties(shape).attribute(QStringLiteral("name")) == it.name)
                places << SlideXml::at(shape, QStringLiteral("p:spPr/a:xfrm/a:off")).attribute(QStringLiteral("x"));
        QCOMPARE(places.size(), 4);

        // No room before the first, so its name goes after the last.
        const auto label = LabelPlacement::place(m, m.items[0], cm);
        QVERIFY(label && label->spot == LabelPlacement::Spot::Beside && label->rect.left() > later.last().rect.right());
        m.items[0].start = kMonday.addDays(28);
        QVERIFY(LabelPlacement::place(m, m.items[0], ChartMetrics::forModel(m))->spot == LabelPlacement::Spot::Before);
    }

    void repeatsStartWith()
    {
        const GanttItem task = deadlineItem(0, 1);
        ChartModel m = deadlineChart({task});
        QVERIFY(m.startingRecurrence(m.items[0], Recurrence::Unit::Weeks).end == Recurrence::End::after(5));
        m.items << deadlineItem(0, 26, 1); // to Friday 16 October
        QVERIFY(m.startingRecurrence(m.items[0], Recurrence::Unit::Weeks).end == Recurrence::End::onDate(QDate(2026, 10, 16)));
    }

    void separatingRepeatsKeepsTheFirstsLinks()
    {
        const GanttItem before = deadlineItem(0, 1), task = deadlineItem(1, 1, 1);
        ChartModel m = deadlineChart({before, task});
        m.dependencies = {Dependency{QUuid::createUuid(), before.id, task.id, DependencyType::FinishToStart}};
        m.setRecurrence(task.id, Recurrence::make(Recurrence::Unit::Weeks, Recurrence::End::after(3)));
        const auto result = ChartCommand::separateOccurrences({task.id}).run(m);
        QVERIFY(result);
        QCOMPARE(result->actionName, QStringLiteral("Separate Occurrences"));
        QList<QDate> starts;
        QSet<QUuid> ids;
        for (const GanttItem &it : result->chart.items)
            if (it.row == 1) {
                QVERIFY(!it.isRepeating());
                if (starts.isEmpty())
                    QCOMPARE(it.id, task.id);
                starts << it.start;
                ids << it.id;
            }
        QCOMPARE(starts, (QList<QDate>{kMonday.addDays(1), kMonday.addDays(8), kMonday.addDays(15)}));
        QCOMPARE(ids.size(), 3);
        QVERIFY(result->chart.dependencies == m.dependencies);
        QVERIFY(!ChartCommand::separateOccurrences({before.id}).run(m));
    }

    void separatingRepeatsLeavesTheNameWhereItWas()
    {
        const GanttItem longName = deadlineItem(28, 1), shortName = deadlineItem(28, 5, 1);
        ChartModel m = deadlineChart({longName, shortName});
        m.items[0].name = QStringLiteral("Steering meeting");
        m.items[1].name = QStringLiteral("Visit");
        for (const QUuid &id : {longName.id, shortName.id})
            m.setRecurrence(id, Recurrence::make(Recurrence::Unit::Weeks, Recurrence::End::after(3)));
        Recurrences::separate(m, {longName.id, shortName.id});
        // Automatic would put the first name under the second meeting.
        using P = std::optional<LabelPosition>;
        const QList<P> expected[] = {{LabelPosition::Before, LabelPosition::Hidden, LabelPosition::Hidden},
                                     {std::nullopt, LabelPosition::Hidden, LabelPosition::Hidden}};
        for (int row = 0; row < 2; ++row) {
            QList<P> positions;
            for (const GanttItem &it : m.items)
                if (it.row == row)
                    positions << it.labelPosition;
            QVERIFY(positions == expected[row]);
        }
    }

    void repeatsAreSavedOnlyWhenSet()
    {
        const GanttItem task = deadlineItem(0, 1);
        ChartModel m = deadlineChart({task});
        auto saved = [&] { return FileFormat::encode(ChartProject::make(m)); };
        QVERIFY(!saved().contains("repeats"));
        for (const char *text : {"every 2 weeks until 2027-03-26", "every month by weekday for 6 times", "every day for 1 time"}) {
            m.setRecurrence(task.id, Recurrence::fromText(QString::fromLatin1(text)));
            const auto back = FileFormat::decode(saved(), QStringLiteral("a.gantt"));
            QVERIFY(back.project);
            const auto rule = back.project->activeChart().find(task.id)->recurrence;
            QVERIFY(rule && rule == m.items[0].recurrence);
            QCOMPARE(rule->text(), QString::fromLatin1(text));
        }
        const auto odd = FileFormat::decode(saved().replace("\"days\"", "\"fortnights\""), QStringLiteral("a.gantt"));
        QVERIFY(odd.project && !odd.project->activeChart().find(task.id)->recurrence);
        // Stopped on a chart that was read with one, the key goes too.
        m = FileFormat::decode(saved(), QStringLiteral("a.gantt")).project->activeChart();
        m.setRecurrence(task.id, std::nullopt);
        QVERIFY(!saved().contains("repeats"));
    }

    void wordsThatAreNotARepeat()
    {
        for (const char *text : {"", "every", "every week", "weekly until soon", "every 0 weeks for 2 times", "every week by weekday for 2 times",
                                 "every week for 0 times", "every week for 501 times"})
            QVERIFY2(!Recurrence::fromText(QString::fromLatin1(text)), text);
        QCOMPARE(Recurrence::fromText(QStringLiteral("Fortnightly for 6 times"))->text(), QStringLiteral("every 2 weeks for 6 times"));
    }

    void repeatsTravel()
    {
        const GanttItem task = deadlineItem(0, 1);
        ChartModel m = deadlineChart({task});
        m.items[0].name = QStringLiteral("Meeting");
        QVERIFY(!Interchange::encode(m, Interchange::Format::Csv).contains("Repeats"));
        m.setRecurrence(task.id, Recurrence::make(Recurrence::Unit::Weeks, Recurrence::End::after(3)));
        const auto csv = Interchange::decode(Interchange::encode(m, Interchange::Format::Csv), Interchange::Format::Csv);
        QVERIFY(csv.chart && csv.chart->items.size() == 1);
        QVERIFY(csv.chart->items[0].recurrence == m.items[0].recurrence);
        const auto xml = Interchange::decode(Interchange::encode(m, Interchange::Format::Mspdi), Interchange::Format::Mspdi);
        QVERIFY(xml.chart);
        QStringList names;
        QList<int> starts;
        for (const GanttItem &it : xml.chart->items) {
            names << it.name;
            starts << int(kMonday.daysTo(it.start));
        }
        QCOMPARE(names, (QStringList{QStringLiteral("Meeting 1"), QStringLiteral("Meeting 2"), QStringLiteral("Meeting 3")}));
        QCOMPARE(starts, (QList<int>{0, 7, 14}));
    }

    void templateMovesARepeatsEnd()
    {
        const GanttItem task = deadlineItem(0, 1);
        ChartModel m = deadlineChart({task});
        m.setRecurrence(task.id, Recurrence::make(Recurrence::Unit::Weeks, Recurrence::End::onDate(QDate(2026, 10, 5))));
        const ChartModel made = Templates::newChart(ChartProject::make(m), QDate(2027, 2, 3)).activeChart();
        QVERIFY(made.items[0].recurrence->end == Recurrence::End::onDate(QDate(2027, 2, 15)));
        QCOMPARE(made.occurrences(made.items[0]).size(), 3);
    }

    void assistantSetsAndReadsRepeats()
    {
        auto apply = [](const char *json, const ChartModel &m) {
            return AI::apply(AI::OperationBatch::fromJson(QJsonDocument::fromJson(json).object()).operations, m, AI::HandleTable(m));
        };
        auto named = [](const ChartModel &m, const char *name) {
            for (const GanttItem &it : m.items)
                if (it.name == QLatin1String(name))
                    return it;
            qFatal("no item called %s", name);
        };
        auto r = apply(kAssistantRepeats, deadlineChart({}));
        QCOMPARE(named(r.chart, "Steering").recurrence->text(), QStringLiteral("every 2 weeks until 2026-11-02"));
        QVERIFY(!named(r.chart, "Report").recurrence && !named(r.chart, "Phase").recurrence);
        QCOMPARE(r.report.problems.size(), 2); // "sometimes", and the summary
        const QString state = AI::ChartSnapshot::encode(r.chart).json;
        for (const char *part : {R"("repeats":"every 2 weeks until 2026-11-02")", R"("occurrences":4)", R"("lastOccurrence":"2026-11-02")"})
            QVERIFY2(state.contains(QLatin1String(part)), part);

        r = apply(R"({"summary":"","operations":[{"op":"updateItem","ref":"Steering","repeats":"none"}]})", r.chart);
        QVERIFY(!named(r.chart, "Steering").isRepeating());
        QVERIFY(!AI::ChartSnapshot::encode(r.chart).json.contains(QStringLiteral("repeats")));
        QVERIFY(PromptBuilder::chartGuide().contains(QStringLiteral("never one item for each time")));
    }

    // Deadlines (docs/spec/deadlines.md). The Mac's DeadlineTests pin the same cases.

    void deadlineIsMissedOrMet()
    {
        GanttItem task = deadlineItem(0, 5); // Monday to Friday 25
        QVERIFY(!Deadlines::status(deadlineChart({task}), task));
        const std::tuple<int, int, bool, QString> cases[] = {{24, 1, true, QStringLiteral("Missed by 1 day")},
                                                             {25, 0, false, QStringLiteral("On the day")},
                                                             {29, -4, false, QStringLiteral("4 days to spare")}};
        for (const auto &[day, past, missed, words] : cases) {
            task.deadline = QDate(2026, 9, day);
            const auto s = Deadlines::status(deadlineChart({task}), task);
            QCOMPARE(s->daysPast, past);
            QCOMPARE(s->isMissed(), missed);
            QCOMPARE(s->description(), words);
        }
        // A milestone is judged on its own day.
        GanttItem milestone = deadlineItem(5, 0, 0, ItemKind::Milestone); // Saturday 26
        milestone.deadline = QDate(2026, 9, 26);
        QCOMPARE(Deadlines::status(deadlineChart({milestone}), milestone)->daysPast, 0);
        milestone.deadline = QDate(2026, 9, 25);
        QCOMPARE(Deadlines::status(deadlineChart({milestone}), milestone)->daysPast, 1);

        // A summary on what it holds.
        const GanttItem a = deadlineItem(0, 3, 1), b = deadlineItem(3, 4, 2);
        ChartModel m = deadlineChart({a, b});
        const QUuid summary = Ops::group(m, {a.id, b.id});
        Scheduler::normalize(m);
        Deadlines::set(m, summary, QDate(2026, 9, 27));
        QCOMPARE(Deadlines::status(m, *m.find(summary))->daysPast, 0);
        // Across the clocks changing, in either hemisphere.
        GanttItem longTask = deadlineItem(0, 200);
        longTask.deadline = kMonday.addDays(199);
        QCOMPARE(Deadlines::status(deadlineChart({longTask}), longTask)->daysPast, 0);
        // Only schedule items have one.
        const GanttItem box = deadlineItem(0, 5, 3, ItemKind::Box);
        m.items << box;
        Deadlines::set(m, box.id, kMonday);
        QVERIFY(!m.find(box.id)->deadline);
    }

    void deadlineLimitsSlack()
    {
        const GanttItem task = deadlineItem(0, 5), longTask = deadlineItem(0, 20, 1);
        ChartModel m = deadlineChart({task, longTask});
        const auto without = CriticalPathAnalysis::compute(m);
        QCOMPARE(without.slack(task.id), std::optional<int>(15));
        QVERIFY(!without.isCritical(task.id));
        for (const auto &[day, slack] : {std::pair{24, -1}, {25, 0}, {27, 2}}) {
            Deadlines::set(m, task.id, QDate(2026, 9, day));
            const auto a = CriticalPathAnalysis::compute(m);
            QCOMPARE(a.slack(task.id), std::optional<int>(slack));
            QCOMPARE(a.isCritical(task.id), slack <= 0);
            QCOMPARE(a.slack(longTask.id), std::optional<int>(0));
            QCOMPARE(a.finish, without.finish);
        }
        // One past the plan's finish adds nothing.
        Deadlines::set(m, task.id, QDate(2027, 1, 1));
        const auto later = CriticalPathAnalysis::compute(m);
        QCOMPARE(later.slackDays, without.slackDays);
        QCOMPARE(later.criticalItems, without.criticalItems);
    }

    // Reached back along each kind of link: A is days 0-5, B 6-10 with a deadline on its last
    // day, and a long task holds the finish away.
    void deadlineReachesBackAlongLinks_data()
    {
        QTest::addColumn<int>("type");
        QTest::addColumn<int>("slack");
        QTest::newRow("FS") << int(DependencyType::FinishToStart) << 1;
        QTest::newRow("SS") << int(DependencyType::StartToStart) << 6;
        QTest::newRow("FF") << int(DependencyType::FinishToFinish) << 5;
        QTest::newRow("SF") << int(DependencyType::StartToFinish) << 10;
    }

    void deadlineReachesBackAlongLinks()
    {
        QFETCH(int, type);
        QFETCH(int, slack);
        const GanttItem a = deadlineItem(0, 5), b = deadlineItem(6, 4, 1);
        ChartModel m = deadlineChart({a, b, deadlineItem(0, 40, 2)});
        m.dependencies = {Dependency{QUuid::createUuid(), a.id, b.id, DependencyType(type)}};
        Deadlines::set(m, b.id, QDate(2026, 9, 30));
        const auto analysis = CriticalPathAnalysis::compute(m);
        QCOMPARE(analysis.slack(b.id), std::optional<int>(0));
        QCOMPARE(analysis.slack(a.id), std::optional<int>(slack));
    }

    void deadlineOfAPhaseHoldsAllOfIt()
    {
        const GanttItem task = deadlineItem(0, 3, 2), milestone = deadlineItem(5, 0, 3, ItemKind::Milestone);
        const GanttItem other = deadlineItem(0, 2, 5);
        ChartModel m = deadlineChart({task, milestone, other, deadlineItem(0, 40, 8)});
        const QUuid inner = Ops::group(m, {task.id, milestone.id});
        const QUuid outer = Ops::group(m, {inner, other.id});
        Scheduler::normalize(m);
        QCOMPARE(m.find(inner)->parent, outer);
        Deadlines::set(m, outer, QDate(2026, 9, 25)); // ends at the midnight that starts day 5
        QCOMPARE(Deadlines::status(m, *m.find(outer))->daysPast, 0);
        const auto a = CriticalPathAnalysis::compute(m);
        QCOMPARE(a.slack(task.id), std::optional<int>(2));
        QCOMPARE(a.slack(other.id), std::optional<int>(3));
        QCOMPARE(a.slack(milestone.id), std::optional<int>(0));
    }

    void deadlineSlackCountsWorkingDays()
    {
        const GanttItem task = deadlineItem(0, 5);
        ChartModel m = deadlineChart({task, deadlineItem(0, 40, 1)});
        m.find(task.id)->resourceIDs = {m.addResource(QStringLiteral("Ana"))};
        Scheduler::normalize(m);
        Deadlines::set(m, task.id, QDate(2026, 9, 27)); // the Sunday after its Friday finish
        QCOMPARE(Deadlines::status(m, *m.find(task.id))->daysPast, -2);
        QCOMPARE(CriticalPathAnalysis::compute(m).slack(task.id), std::optional<int>(0));
        Deadlines::set(m, task.id, QDate(2026, 9, 29));
        QCOMPARE(CriticalPathAnalysis::compute(m).slack(task.id), std::optional<int>(2));
    }

    void deadlineMarkStandsAtTheEndOfItsDay()
    {
        const GanttItem task = deadlineItem(0, 8); // to Monday 28
        ChartModel m = deadlineChart({task});
        Deadlines::set(m, task.id, QDate(2026, 9, 26)); // Saturday
        ChartMetrics cm = ChartMetrics::forModel(m);
        auto day = [&](int d) { return cm.xForDate(kMonday.addDays(d)); };
        DeadlineMark mark = DeadlineMark::marks(m, cm).value(0);
        QCOMPARE(mark.x, day(6));
        QVERIFY(mark.isMissed && mark.overrun());
        QCOMPARE(mark.overrun()->x2(), day(8));

        m.page.hidesWeekends = true;
        cm = ChartMetrics::forModel(m);
        mark = DeadlineMark::marks(m, cm).value(0);
        QCOMPARE(mark.x, day(5));
        QVERIFY(mark.isMissed);

        Deadlines::set(m, task.id, QDate(2026, 9, 30));
        mark = DeadlineMark::marks(m, cm).value(0);
        QVERIFY(!mark.isMissed && !mark.overrun());
        // One from before the project begins stays on the page.
        Deadlines::set(m, task.id, QDate(2026, 9, 1));
        QVERIFY(DeadlineMark::marks(m, cm).value(0).rect().left() >= 0);
    }

    void deadlinesInAClosedPhaseShowOnlyWhenMissed()
    {
        const GanttItem late = deadlineItem(0, 5, 1), fine = deadlineItem(0, 2, 2);
        ChartModel m = deadlineChart({late, fine});
        const QUuid summary = Ops::group(m, {late.id, fine.id});
        Scheduler::normalize(m);
        Deadlines::set(m, late.id, QDate(2026, 9, 23));
        Deadlines::set(m, fine.id, QDate(2026, 9, 23));
        Deadlines::set(m, summary, QDate(2026, 9, 30));
        QCOMPARE(DeadlineMark::marks(m, ChartMetrics::forModel(m)).size(), 3);

        Ops::setCollapsed(m, {summary}, true);
        const ChartMetrics cm = ChartMetrics::forModel(m);
        const auto marks = DeadlineMark::marks(m, cm);
        QSet<QUuid> shown;
        const double row = cm.yForRow(m.find(summary)->row);
        for (const DeadlineMark &mark : marks) {
            shown << mark.id;
            QVERIFY(mark.top >= row && mark.bottom <= row + cm.rowHeight);
        }
        QCOMPARE(shown, (QSet<QUuid>{late.id, summary}));
        const QSet<QUuid> only{summary};
        QCOMPARE(DeadlineMark::marks(m, cm, &only).size(), 2);
    }

    void deadlinePicturesTakeInItsMark()
    {
        const GanttItem task = deadlineItem(0, 5);
        ChartModel m = deadlineChart({task});
        Deadlines::set(m, task.id, QDate(2027, 1, 20));
        const ChartMetrics cm = ChartMetrics::forModel(m);
        const DeadlineMark mark = DeadlineMark::marks(m, cm).value(0);
        QVERIFY(cm.width() > mark.rect().right());
        QVERIFY(ChartPicture::contentRect(m, cm).contains(mark.rect()));
        QVERIFY(ClipboardExport::itemsRegion(m, cm, {task.id}).contains(mark.rect()));
        // Once it's missed it's dashed on to the item's end, in the whole chart and a selection.
        for (const QList<QUuid> &ids : {QList<QUuid>(), QList<QUuid>{task.id}}) {
            Deadlines::set(m, task.id, QDate(2026, 9, 25));
            QVERIFY(!ChartPicture::data(m, ChartPicture::Format::Svg, ids).contains("stroke-dasharray=\"3,2\""));
            Deadlines::set(m, task.id, QDate(2026, 9, 23));
            QVERIFY(ChartPicture::data(m, ChartPicture::Format::Svg, ids).contains("stroke-dasharray=\"3,2\""));
        }
    }

    void deadlineMovesALabelBesideAlong()
    {
        GanttItem task = deadlineItem(0, 1);
        task.name = QStringLiteral("A name too long for a bar of one day");
        ChartModel m = deadlineChart({task});
        const ChartMetrics cm = ChartMetrics::forModel(m);
        const double end = cm.xForDate(kMonday.addDays(2));
        QVERIFY(LabelPlacement::place(m, *m.find(task.id), cm)->rect.left() < end);
        Deadlines::set(m, task.id, QDate(2026, 9, 22));
        QVERIFY(LabelPlacement::place(m, *m.find(task.id), cm)->rect.left() > end);
    }

    // A drag's preview and its commit are the same chart, so its marks are too: the deadline
    // stays put as the task passes it.
    void deadlineStaysPutAsItsItemMoves()
    {
        const GanttItem task = deadlineItem(0, 5);
        ChartModel m = deadlineChart({task});
        Deadlines::set(m, task.id, QDate(2026, 9, 28));
        const DeadlineMark before = DeadlineMark::marks(m, ChartMetrics::forModel(m)).value(0);
        const ChartModel moved = Grouping::moved(m, {task.id}, {task.id}, {task.id}, task.id, 5, 0, nullptr);
        const DeadlineMark after = DeadlineMark::marks(moved, ChartMetrics::forModel(moved)).value(0);
        QVERIFY(!before.isMissed && after.isMissed);
        QCOMPARE(after.x, before.x);
    }

    void deadlineIsKeptByCopiesAndAnEarlierStart()
    {
        const GanttItem task = deadlineItem(0, 5);
        ChartModel m = deadlineChart({task});
        Deadlines::set(m, task.id, QDate(2026, 9, 24));
        m.projectStart = kMonday.addDays(-10);
        Scheduler::normalize(m);
        QCOMPARE(Deadlines::status(m, *m.find(task.id))->daysPast, 1);

        ChartProject p = ChartProject::make(m);
        p.duplicateSheet(p.activeSheetID);
        QCOMPARE(p.sheets.size(), 2);
        for (const ChartSheet &s : p.sheets)
            QCOMPARE(s.chart.items[0].deadline, std::optional(QDate(2026, 9, 24)));
        const QList<QUuid> pasted = Ops::pasteSubset(m, Ops::copySubset(m, {task.id}), 1, 1);
        QCOMPARE(m.find(pasted.value(0))->deadline, std::optional(QDate(2026, 9, 24)));
    }

    void deadlineIsSavedAsAPlainDayAndOnlyWhenSet()
    {
        const GanttItem task = deadlineItem(0, 5);
        ChartModel m = deadlineChart({task});
        auto saved = [&] { return FileFormat::encode(ChartProject::make(m)); };
        QVERIFY(!saved().contains("deadline"));
        Deadlines::set(m, task.id, QDate(2026, 12, 18));
        const QByteArray text = saved();
        QVERIFY(text.contains("\"2026-12-18\""));
        auto opened = FileFormat::decode(text, QStringLiteral("a.gantt"));
        QVERIFY(opened.project);
        QCOMPARE(opened.project->activeChart().find(task.id)->deadline, std::optional(QDate(2026, 12, 18)));
        // Removed from a chart that was read with one, the key goes too.
        m = opened.project->activeChart();
        Deadlines::set(m, task.id, std::nullopt);
        QVERIFY(!saved().contains("deadline"));
        for (const char *bad : {"\"soon\"", "12"}) {
            opened = FileFormat::decode(QByteArray(text).replace("\"2026-12-18\"", bad), QStringLiteral("a.gantt"));
            QVERIFY(opened.project && !opened.project->activeChart().find(task.id)->deadline);
        }
    }

    void deadlineTravels()
    {
        for (const auto f : {Interchange::Format::Csv, Interchange::Format::Mspdi}) {
            const GanttItem task = deadlineItem(0, 5);
            ChartModel m = deadlineChart({task, deadlineItem(0, 2, 1)});
            QVERIFY(!Interchange::encode(m, f).contains("Deadline"));
            Deadlines::set(m, task.id, QDate(2026, 10, 2));
            const QByteArray data = Interchange::encode(m, f);
            if (f == Interchange::Format::Mspdi)
                QVERIFY(data.contains("<Deadline>2026-10-02T17:00:00</Deadline>"));
            const auto back = Interchange::decode(data, f);
            QVERIFY(back.chart);
            QCOMPARE(back.chart->items.size(), 2);
            QCOMPARE(back.chart->items[0].deadline, std::optional(QDate(2026, 10, 2)));
            QVERIFY(!back.chart->items[1].deadline);
        }
        QString error;
        // A due date is still the finish.
        const auto csv = Interchange::Csv::read("Name,Start,Due Date,Finish By\r\nBuild,2026-01-05,2026-01-09,2026-01-12\r\n", error);
        QCOMPARE(csv.tasks.value(0).finish, QDate(2026, 1, 9));
        QCOMPARE(csv.tasks.value(0).deadline, QDate(2026, 1, 12));

        // Of MS Project's constraints, only "Finish No Later Than" is read as one.
        auto deadline = [&](int type, const QByteArray &extra = {}) {
            const QByteArray xml = "<Project><Tasks><Task><UID>1</UID><Name>A</Name><OutlineLevel>1</OutlineLevel>"
                                   "<Start>2026-01-05T08:00:00</Start><Finish>2026-01-09T17:00:00</Finish><ConstraintType>"
                                   + QByteArray::number(type) + "</ConstraintType><ConstraintDate>2026-01-14T17:00:00</ConstraintDate>"
                                   + extra + "</Task></Tasks></Project>";
            return Interchange::Mspdi::read(xml, error).tasks.value(0).deadline;
        };
        for (int type = 0; type <= 6; ++type)
            QVERIFY(!deadline(type).isValid());
        QCOMPARE(deadline(7), QDate(2026, 1, 14));
        QCOMPARE(deadline(7, "<Deadline>2026-01-12T00:00:00</Deadline>"), QDate(2026, 1, 12));
    }

    void assistantSetsAndReadsDeadlines()
    {
        auto apply = [](const char *json, const ChartModel &m) {
            return AI::apply(AI::OperationBatch::fromJson(QJsonDocument::fromJson(json).object()).operations, m, AI::HandleTable(m));
        };
        auto named = [](const ChartModel &m, const char *name) {
            for (const GanttItem &it : m.items)
                if (it.name == QLatin1String(name))
                    return it;
            qFatal("no item called %s", name);
        };
        auto r = apply(kAssistantDeadlines, deadlineChart({}));
        QCOMPARE(named(r.chart, "Build").deadline, std::optional(QDate(2026, 9, 23)));
        QVERIFY(!named(r.chart, "Ship").deadline && !named(r.chart, "Frame").deadline);
        QCOMPARE(r.report.problems.size(), 2); // the box, and "soon"

        const QString state = AI::ChartSnapshot::encode(r.chart).json;
        for (const char *part : {R"("deadline":"2026-09-23")", R"("daysPastDeadline":2)", R"("deadlines":1)", R"("missedDeadlines":1)"})
            QVERIFY2(state.contains(QLatin1String(part)), part);
        QCOMPARE(PlanSummary::compute(r.chart).missedDeadlines, 1);
        QCOMPARE(Deadlines::missed(r.chart), QList<QUuid>{named(r.chart, "Build").id});

        r = apply(R"({"summary":"","operations":[{"op":"updateItem","ref":"Build","deadline":"none"}]})", r.chart);
        QVERIFY(!named(r.chart, "Build").deadline);
        QVERIFY(!AI::ChartSnapshot::encode(r.chart).json.contains(QStringLiteral("eadline")));
        QVERIFY(PromptBuilder::chartGuide().contains(QStringLiteral("so never move a deadline to make a plan fit")));
    }

    // A refresh leaves one alone while GitLab's due date moves the finish, and a push never
    // offers it.
    void gitlabLeavesDeadlinesAlone()
    {
        ChartProject p = gitlabProject();
        QJsonArray issues = gitlabIssues();
        const QUuid c = p.connections[0].id;
        GitLab::refresh(p, c, GitLab::Fetched::fromJson(issues), kGitLabToday);
        auto design = [&]() -> GanttItem & {
            for (GanttItem &it : p.activeChart().items)
                if (it.name == QLatin1String("Design the importer"))
                    return it;
            qFatal("no such item");
        };
        const QDate finish = design().finish(), promised(2027, 1, 9);
        design().deadline = promised;
        QVERIFY(GitLab::pending(p, p.activeSheetID, design().id).isEmpty());
        for (qsizetype i = 0; i < issues.size(); ++i)
            if (QJsonObject o = issues[i].toObject(); o[QStringLiteral("title")] == QStringLiteral("Design the importer")) {
                o[QStringLiteral("due_date")] = QStringLiteral("2027-01-14");
                issues[i] = o;
            }
        GitLab::refresh(p, c, GitLab::Fetched::fromJson(issues), kGitLabToday);
        QVERIFY(design().finish() > finish);
        QCOMPARE(design().deadline, std::optional(promised));
        QVERIFY(Deadlines::status(p.activeChart(), design())->isMissed());
    }


    // Templates (docs/spec/templates.md): the Mac's TemplateTests, case for case.

    void templateMovesEveryDateByWholeWeeksIntoTheWeekChosen()
    {
        ChartProject project = templatePlan();
        project.activeChart().page.fixedDate = QDate(2026, 9, 23);
        struct Case { QDate chosen, start, deadline, fixed; };
        // A Thursday, eight weeks on, and a Sunday, three weeks back.
        for (const Case &c : {Case{{2026, 11, 19}, {2026, 11, 16}, {2026, 11, 20}, {2026, 11, 18}},
                              Case{{2026, 9, 6}, {2026, 8, 31}, {2026, 9, 4}, {2026, 9, 2}}}) {
            const ChartModel m = Templates::newChart(project, c.chosen).activeChart();
            QCOMPARE(m.projectStart, c.start);
            QCOMPARE(m.projectStart.daysTo(m.projectEnd), 28);
            QCOMPARE(itemNamed(m, "Build").deadline, c.deadline);
            QCOMPARE(m.page.fixedDate, c.fixed);
            QCOMPARE(itemNamed(m, "Build").start, c.start);
            QCOMPARE(itemNamed(m, "Build").duration, 5);
            QCOMPARE(itemNamed(m, "Done").start, c.start.addDays(7));
        }
    }

    void templateStartingMidweekKeepsItsWeekday()
    {
        ChartModel m = ChartModel::makeNew(kMonday);
        m.projectStart = QDate(2026, 9, 23);
        GanttItem build = GanttItem::make(ItemKind::Task, m.projectStart, 0);
        build.duration = 3;
        m.items = {build};
        const ChartModel started = Templates::newChart(ChartProject::make(m), QDate(2027, 1, 4)).activeChart();
        QCOMPARE(started.projectStart, QDate(2027, 1, 6));
        QCOMPARE(started.items.first().start, QDate(2027, 1, 6));
    }

    void templateInTheSameWeekMovesNothing()
    {
        QCOMPARE(Templates::newChart(templatePlan(), QDate(2026, 9, 27)).activeChart().projectStart, kMonday);
    }

    // Through a file and back, since dates here are plain days and only a file's are moments.
    void templateClockChangesMoveNothingByADay()
    {
        for (const char *zone : {"Australia/Sydney", "America/New_York", "Europe/London"}) {
            const InTimeZone there(zone);
            for (const QDate &date : {QDate(2027, 1, 13), QDate(2027, 4, 14), QDate(2027, 7, 14), QDate(2027, 10, 13)}) {
                const auto read = FileFormat::decode(FileFormat::encode(templatePlan()), {});
                QVERIFY(read.project);
                const ChartProject started = Templates::newChart(*read.project, date);
                const auto back = FileFormat::decode(FileFormat::encode(started), {});
                QVERIFY(back.project);
                for (const ChartProject &p : {started, *back.project}) {
                    const ChartModel &m = p.activeChart();
                    QCOMPARE(m.projectStart, date.addDays(-2));
                    QCOMPARE(m.projectStart.daysTo(m.projectEnd), 28);
                    QCOMPARE(itemNamed(m, "Build").start, m.projectStart);
                    QCOMPARE(itemNamed(m, "Build").deadline, date.addDays(2));
                }
            }
        }
    }

    void templateTabsKeepTheirDistance()
    {
        ChartProject project = templatePlan();
        const QUuid first = project.activeSheetID;
        const QUuid second = project.addSheet();
        ChartModel later = ChartModel::makeNew(kMonday);
        later.projectStart = QDate(2026, 10, 14);
        later.items = {GanttItem::make(ItemKind::Task, later.projectStart, 0)};
        project.sheets[project.indexOf(second)].chart = later;
        const ChartProject started = Templates::newChart(project, QDate(2027, 2, 1));
        QCOMPARE(started.sheets[started.indexOf(first)].chart.projectStart, QDate(2027, 2, 1));
        QCOMPARE(started.sheets[started.indexOf(second)].chart.projectStart, QDate(2027, 2, 24));
        QCOMPARE(started.activeSheetID, second);
    }

    void templateHolidaysStayAndWorkSettlesRoundThem()
    {
        ChartProject project = templatePlan();
        project.activeChart().setHolidays({{QDate(2026, 12, 25), QStringLiteral("Christmas Day")}});
        const ChartModel m = Templates::newChart(project, QDate(2026, 12, 21)).activeChart();
        QCOMPARE(m.holidays.size(), 1);
        QCOMPARE(m.holidays.first().date, QDate(2026, 12, 25));
        // Five working days over Christmas finish on the Monday, and the milestone after them
        // follows.
        QCOMPARE(itemNamed(m, "Build").workDays, 5);
        QCOMPARE(itemNamed(m, "Build").finish(), QDate(2026, 12, 29));
        QVERIFY(itemNamed(m, "Done").start >= QDate(2026, 12, 29));
    }

    // A chart opens on the days it was saved on, whatever the time zone: winter and summer starts,
    // with days on both sides of the clock changes, saved in each zone and read in each. The
    // Mac's SavedDaysTests pin the same cases.
    void savedDaysAreTheSameEverywhere_data()
    {
        QTest::addColumn<QByteArray>("savedIn");
        for (const char *zone : kSavedDayZones)
            QTest::newRow(zone) << QByteArray(zone);
    }

    void savedDaysAreTheSameEverywhere()
    {
        QFETCH(QByteArray, savedIn);
        const QList<QDate> starts{{2026, 1, 5}, {2026, 5, 4}, {2026, 9, 21}};
        const QList<QDate> others{{2026, 3, 30}, {2026, 7, 13}, {2026, 12, 7}, {2027, 2, 1}};
        QList<QJsonObject> files;
        {
            const InTimeZone there(savedIn);
            for (const QDate &start : starts)
                files << savedDaysFile(start, others, [](const QDate &d) { return d.startOfDay().toUTC().toString(Qt::ISODate); });
        }
        for (const char *zone : kSavedDayZones) {
            const InTimeZone here(zone);
            for (int i = 0; i < files.size(); ++i) {
                const auto read = FileFormat::projectFromJson(files[i]);
                QVERIFY(read.project);
                const ChartModel &m = read.project->activeChart();
                const QByteArray where = savedIn + " read in " + zone;
                QVERIFY2(m.projectStart == starts[i], where + ": " + m.projectStart.toString(Qt::ISODate).toUtf8());
                QVERIFY2(m.projectEnd == others[3], where);
                QVERIFY2(m.page.fixedDate == others[0], where);
                QVERIFY2(m.items[0].start == starts[i], where);
                QVERIFY2(m.items[0].baselineStart == others[1] && m.items[0].baselineFinish == others[2], where);
                const auto kept = std::find_if(m.baselines.begin(), m.baselines.end(), [](const ChartBaseline &b) { return b.spans.has_value(); });
                QVERIFY2(kept != m.baselines.end(), where);
                const ChartBaseline::Span span = kept->spans->value(m.items[0].id);
                QVERIFY2(span.start == others[0] && span.finish == others[2], where);
                // Saved again, it's the same days.
                const auto again = FileFormat::projectFromJson(FileFormat::projectToJson(*read.project));
                QVERIFY(again.project);
                QVERIFY2(again.project->activeChart().projectStart == starts[i] && again.project->activeChart().projectEnd == others[3], where);
                QVERIFY2(again.project->activeChart().items[0].baselineFinish == others[2], where);
            }
        }
    }

    // A Mac's drag can leave half days, which are still in their day.
    void savedHalfDaysStayInTheirDay()
    {
        const auto readIn = [](const char *zone, const char *start, const char *halfway) {
            const InTimeZone here(zone);
            const QDate day(2026, 5, 4);
            QJsonObject file = savedDaysFile(day, {day, day, day, day}, [&](const QDate &) { return QString::fromLatin1(start); });
            QJsonArray sheets = file["sheets"].toArray();
            QJsonObject sheet = sheets.at(0).toObject(), chart = sheet["chart"].toObject();
            QJsonArray items = chart["items"].toArray();
            QJsonObject item = items.at(0).toObject();
            item["baselineFinish"] = QString::fromLatin1(halfway);
            items[0] = item;
            chart["items"] = items;
            sheet["chart"] = chart;
            sheets[0] = sheet;
            file["sheets"] = sheets;
            const auto read = FileFormat::projectFromJson(file);
            return read.project ? read.project->activeChart().items[0].baselineFinish : std::nullopt;
        };
        // Noon on the 6th in Sydney, read in London and at home.
        QCOMPARE(readIn("Europe/London", "2026-05-03T14:00:00Z", "2026-05-06T02:00:00Z"), std::optional<QDate>(QDate(2026, 5, 6)));
        QCOMPARE(readIn("Australia/Sydney", "2026-05-03T14:00:00Z", "2026-05-06T02:00:00Z"), std::optional<QDate>(QDate(2026, 5, 6)));
        // Three in the afternoon in London is not the next day.
        QCOMPARE(readIn("Europe/London", "2026-05-03T23:00:00Z", "2026-05-06T14:00:00Z"), std::optional<QDate>(QDate(2026, 5, 6)));
    }

    void savedDaysOfTheSampleAndTemplates()
    {
        for (const char *zone : kSavedDayZones) {
            const InTimeZone here(zone);
            const auto r = FileFormat::load(sample());
            QVERIFY(r.project);
            for (const ChartSheet &s : r.project->sheets)
                QCOMPARE(s.chart.projectStart, QDate(2026, 5, 4));
            const QVector<ChartTemplate> builtIn = TemplateLibrary::builtIn();
            QVERIFY(!builtIn.isEmpty());
            for (const ChartTemplate &t : builtIn)
                QCOMPARE(t.project.activeChart().projectStart, QDate(2026, 1, 5));
        }
    }

    // The port's own: a Mac chart's half days, which it keeps in the item's JSON, move with it.
    void templateKeepsFractionsOfADay()
    {
        QJsonObject json = FileFormat::projectToJson(templatePlan());
        QJsonArray sheets = json.value("sheets").toArray();
        QJsonObject sheet = sheets.at(0).toObject(), chart = sheet.value("chart").toObject();
        QJsonArray items = chart.value("items").toArray();
        QJsonObject done = items.at(2).toObject();
        done["startDay"] = 7.5;
        items[2] = done;
        chart["items"] = items;
        sheet["chart"] = chart;
        sheets[0] = sheet;
        json["sheets"] = sheets;
        const auto read = FileFormat::projectFromJson(json);
        QVERIFY(read.project);
        const QJsonObject out = FileFormat::projectToJson(Templates::newChart(*read.project, QDate(2027, 3, 3)));
        const QJsonObject moved = out.value("sheets").toArray().at(0).toObject().value("chart").toObject();
        QCOMPARE(moved.value("projectStart").toString(), macInstant(QDate(2027, 3, 1)));
        QCOMPARE(moved.value("items").toArray().at(2).toObject().value("startDay").toDouble(), 7.5);
    }

    void templateSavingLeavesOutTheRecordAndKeepsThePlan()
    {
        QTemporaryDir dir;
        const TemplateLibrary library(dir.filePath("Templates"));
        const ChartProject original = templatePlan();
        QVERIFY(library.save(original, "Ours"));
        QCOMPARE(itemNamed(original.activeChart(), "Build").percentComplete, 0.6);
        QCOMPARE(library.templates().size(), 1);
        const ChartProject saved = library.templates().first().project;
        QVERIFY(hasNoRecord(saved));
        const ChartModel &m = saved.activeChart(), &before = original.activeChart();
        const GanttItem build = itemNamed(m, "Build");
        QCOMPARE(build.notes, QStringLiteral("Two parts"));
        QVERIFY(build.isLocked);
        QCOMPARE(build.deadline, QDate(2026, 9, 25));
        QCOMPARE(build.resourceIDs, QVector<QUuid>{before.resources.first().id});
        QVERIFY(itemNamed(m, "Phase").isCollapsed);
        QCOMPARE(m.dependencies.size(), 1);
        QCOMPARE(m.dependencies.first().id, before.dependencies.first().id);
        QVERIFY(m.theme == before.theme);
    }

    void templateFilePutInTheFolderByHandLosesItsRecordToo()
    {
        QTemporaryDir dir;
        QCOMPARE(FileFormat::save(dir.filePath("Dropped in.gantt"), templatePlan()), QString());
        const auto templates = TemplateLibrary(dir.path()).templates();
        QCOMPARE(templateNames(templates), QStringList{"Dropped in"});
        QVERIFY(!templates.first().isBuiltIn);
        QVERIFY(!hasNoRecord(templates.first().project));
        QVERIFY(hasNoRecord(Templates::newChart(templates.first().project, kMonday)));
    }

    // And references this build can't read go with those it can, though it would otherwise
    // keep them.
    void templateUnknownKeysSurviveButAnUnreadableConnectionDoesNot()
    {
        QJsonObject json = FileFormat::projectToJson(templatePlan());
        json["fromLater"] = "kept";
        json["connections"] = "not a list";
        QJsonArray sheets = json.value("sheets").toArray();
        QJsonObject sheet = sheets.at(0).toObject(), chart = sheet.value("chart").toObject();
        QJsonArray items = chart.value("items").toArray();
        QJsonObject build = items.at(1).toObject();
        build["external"] = "not a reference";
        build["fromLater"] = "kept too";
        items[1] = build;
        chart["items"] = items;
        sheet["chart"] = chart;
        sheets[0] = sheet;
        json["sheets"] = sheets;
        const auto read = FileFormat::projectFromJson(json);
        QVERIFY(read.project);
        const QJsonObject written = FileFormat::projectToJson(Templates::withoutRecord(*read.project));
        QCOMPARE(written.value("fromLater").toString(), QStringLiteral("kept"));
        QVERIFY(!written.contains("connections"));
        const QJsonObject item =
            written.value("sheets").toArray().at(0).toObject().value("chart").toObject().value("items").toArray().at(1).toObject();
        QCOMPARE(item.value("fromLater").toString(), QStringLiteral("kept too"));
        QVERIFY(!item.contains("external"));
        QVERIFY(!item.contains("baselineStart"));
    }

    void templateSavingReplacingRenamingAndRemoving()
    {
        QTemporaryDir dir;
        const TemplateLibrary library(dir.filePath("Templates"));
        QVERIFY(library.templates().isEmpty());
        QVERIFY(library.save(templatePlan(), "  Zebra "));
        QVERIFY(library.save(templatePlan(), "acme"));
        QCOMPARE(templateNames(library.templates()), QStringList({"acme", "Zebra"}));

        QCOMPARE(library.existingName("ACME"), QStringLiteral("acme"));
        ChartProject changed = templatePlan();
        changed.renameSheet(changed.activeSheetID, "Changed");
        QVERIFY(library.save(changed, "Acme"));
        QCOMPARE(templateNames(library.templates()), QStringList({"Acme", "Zebra"}));
        QCOMPARE(library.templates().first().project.activeSheet().name, QStringLiteral("Changed"));

        QString error;
        QVERIFY(!library.rename("Acme", "zebra", &error));
        QCOMPARE(error, TemplateLibrary::nameInUseMessage("Zebra"));
        QVERIFY(library.rename("Acme", "ACME"));
        QCOMPARE(templateNames(library.templates()), QStringList({"ACME", "Zebra"}));
        QVERIFY(library.rename("Zebra", "House plan"));
        QCOMPARE(templateNames(library.templates()), QStringList({"ACME", "House plan"}));
        QVERIFY(library.remove("ACME"));
        QCOMPARE(templateNames(library.templates()), QStringList{"House plan"});
        QVERIFY(!library.remove("ACME", &error));
        QCOMPARE(error, TemplateLibrary::notFoundMessage());
    }

    void templateNamesThatCantBeUsed()
    {
        QTemporaryDir dir;
        const TemplateLibrary library(dir.filePath("Templates"));
        QString error;
        QVERIFY(!library.save(templatePlan(), "  ", &error));
        QCOMPARE(error, TemplateLibrary::emptyNameMessage());
        QVERIFY(!library.save(templatePlan(), "simple project", &error));
        QCOMPARE(error, QStringLiteral("“Simple Project” is one of the built-in templates. Choose another name."));
        QVERIFY(library.templates().isEmpty());
        QCOMPARE(library.save(templatePlan(), "Q1/Q2: plan"), QStringLiteral("Q1-Q2- plan"));
        QCOMPARE(library.save(templatePlan(), ".hidden"), QStringLiteral("-hidden"));
        QCOMPARE(templateNames(library.templates()), QStringList({"-hidden", "Q1-Q2- plan"}));
        QCOMPARE(library.existingName("Q1/Q2: plan"), QStringLiteral("Q1-Q2- plan"));
    }

    void templateFileThatDoesntReadIsLeftOut()
    {
        QTemporaryDir dir;
        const TemplateLibrary library(dir.path());
        QVERIFY(library.save(templatePlan(), "Good"));
        QCOMPARE(FileFormat::write(dir.filePath("Bad.gantt"), "not a chart"), QString());
        QCOMPARE(FileFormat::write(dir.filePath("Later.gantt"), R"({"formatVersion": 999})"), QString());
        QCOMPARE(FileFormat::write(dir.filePath("Readme.txt"), "notes"), QString());
        QCOMPARE(templateNames(library.templates()), QStringList{"Good"});
        // It's still in the way of its name.
        QCOMPARE(library.existingName("later"), QStringLiteral("Later"));
    }

    void templateBuiltInsAreReadyToUse()
    {
        for (const char *zone : {"UTC", "Pacific/Pago_Pago", "America/Los_Angeles", "Asia/Kolkata", "Australia/Sydney", "Pacific/Kiritimati"}) {
            const InTimeZone there(zone);
            const auto templates = TemplateLibrary::builtIn();
            QCOMPARE(templateNames(templates), QStringList({"Simple Project", "Product Launch", "Software Release", "Event", "Roadmap"}));
            for (const ChartTemplate &t : templates) {
                QVERIFY(t.isBuiltIn);
                QCOMPARE(t.project.activeChart().projectStart, QDate(2026, 1, 5));
                const ChartProject project = Templates::newChart(t.project, QDate(2027, 3, 3));
                QCOMPARE(project.sheets.size(), 1);
                QCOMPARE(project.activeSheet().name, t.name);
                const ChartModel &m = project.activeChart();
                QCOMPARE(m.projectStart, QDate(2027, 3, 1));
                QVERIFY(m.items.size() >= 10 && m.items.size() <= 20);
                QVERIFY(m.resources.isEmpty());
                for (int i = 0; i < m.items.size(); ++i) {
                    const GanttItem &it = m.items[i], &was = t.project.activeChart().items[i];
                    QVERIFY2(it.start >= m.projectStart && it.finish() <= m.projectEnd && it.row < m.rowCount, qPrintable(it.name));
                    // Nothing in them breaks a link or needs settling, so everything keeps its place.
                    QCOMPARE(m.projectStart.daysTo(it.start), t.project.activeChart().projectStart.daysTo(was.start));
                    QCOMPARE(it.duration, was.duration);
                }
                QVERIFY(Deadlines::missed(m).isEmpty());
                for (const Dependency &d : m.dependencies)
                    QVERIFY(m.lagDays(d).value_or(-1) >= 0);
                QStringList findings;
                for (const DesignReview::Finding &f : DesignReview::review(m).findings)
                    findings << f.detail;
                QCOMPARE(findings, QStringList());
            }
        }
    }

    // Swimlanes (docs/spec/swimlanes.md): the Mac's SwimlaneTests, case for case.
    //
    // Work stays in its lane.
    void swimlaneGroupingGrowsTheLaneItsIn()
    {
        auto [m, ids] = laneChart();
        const QStringList before = lanesOf(m, ids);
        const QUuid s = Ops::group(m, {ids[2], ids[3]});
        Scheduler::normalize(m);
        QCOMPARE(spans(m), (Spans{{0, 2}, {2, 4}}));
        QCOMPARE(m.find(s)->row, 2);
        QCOMPARE(rowsOf(m, ids), (QList<int>{0, 1, 3, 4, 5, 6}));
        QCOMPARE(lanesOf(m, ids), before);
    }

    // The Mac lifts a bar that sits level with or beneath its children as the chart settles, in
    // the first child's own lane (aBarDoesntRiseIntoTheLaneAbove). The port's settling leaves
    // rows alone, so what's pinned here is that it does, lanes and all, and that grouping puts
    // the bar in the lane of the first of what's grouped.
    void swimlaneABarDoesntRiseIntoTheLaneAbove()
    {
        ChartModel m = ChartModel::makeNew(kMonday);
        m.items.clear();
        const QUuid a = task(m, 0, 5, 1).id, b = task(m, 0, 5, 2).id;
        m.swimlanes = {Swimlane::make(QStringLiteral("A"), 0, 1), Swimlane::make(QStringLiteral("B"), 1, 1),
                       Swimlane::make(QStringLiteral("C"), 2, 1)};
        const QUuid s = Ops::group(m, {a, b});
        QCOMPARE(spans(m), (Spans{{0, 1}, {1, 2}, {3, 1}}));
        QCOMPARE(rowsOf(m, {s, a, b}), (QList<int>{1, 2, 3}));
        const ChartModel before = m;
        Scheduler::normalize(m);
        QCOMPARE(rowsOf(m, {s, a, b}), rowsOf(before, {s, a, b}));
        QCOMPARE(spans(m), spans(before));
    }

    void swimlaneDroppingIntoASummaryOpensTheRowInItsLane()
    {
        auto [m, ids] = laneChart();
        Ops::group(m, {ids[2], ids[3]});
        Scheduler::normalize(m);
        // The task in no lane, dropped on the first child's row.
        Grouping::Drop drop;
        const ChartModel moved = movedByLanes(m, ids[5], -3, &drop);
        QVERIFY(!drop.to.isNull());
        QCOMPARE(spans(moved), (Spans{{0, 2}, {2, 5}}));
        QCOMPARE(lanesOf(moved, ids), (QStringList{"Design", "Design", "Build", "Build", "Build", "Build"}));
    }

    // The row beneath a phase is its own to drop at the end of, unless it's another lane's.
    void swimlaneAGroupDoesntReachIntoTheNextLane()
    {
        auto [m, ids] = laneChart();
        const QUuid s = Ops::group(m, {ids[0], ids[1]});
        Scheduler::normalize(m);
        QCOMPARE(m.swimlanes[0].end(), 3);
        // Row 3 is free, so only the lane keeps it from the group.
        const QUuid taken = ids[2];
        m.items.removeIf([&](const GanttItem &it) { return it.id == taken; });
        QVERIFY(!Grouping::rows(m, s, true).contains(3));
        m.swimlanes.clear();
        QVERIFY(Grouping::rows(m, s, true).contains(3));
    }

    void swimlaneOutdentingKeepsBothLanesWhole()
    {
        auto [m, ids] = laneChart();
        const QUuid s = Ops::group(m, {ids[2], ids[3], ids[4]});
        Scheduler::normalize(m);
        Ops::outdent(m, {ids[2]});
        Scheduler::normalize(m);
        QVERIFY(m.find(ids[2])->parent.isNull());
        QCOMPARE(m.find(s)->row, 2);
        QCOMPARE(spans(m), (Spans{{0, 2}, {2, 4}}));
        QCOMPARE(lanesOf(m, ids), (QStringList{"Design", "Design", "Build", "Build", "Build", ""}));
    }

    // A collapsed phase takes its folded rows out of the lane it leaves and into the one it lands in.
    void swimlaneACollapsedPhaseCarriesItsRows()
    {
        auto [m, ids] = laneChart();
        const QUuid s = Ops::group(m, {ids[2], ids[3]});
        Ops::setCollapsed(m, {s}, true);
        Scheduler::normalize(m);
        Grouping::Drop drop;
        const ChartModel moved = movedByLanes(m, s, -1, &drop);
        QCOMPARE(spans(moved), (Spans{{0, 4}, {4, 2}}));
        QCOMPARE(lanesOf(moved, {s, ids[2], ids[3], ids[4]}), (QStringList{"Design", "Design", "Design", "Build"}));
    }

    // One whose only rows were folded away under a phase in another lane keeps a row when the phase goes.
    void swimlaneNeverLosesItsLastRow()
    {
        auto [m, ids] = laneChart();
        const QUuid s = Ops::group(m, {ids[1], ids[2]});
        Scheduler::normalize(m);
        m.swimlanes = {Swimlane::make(QStringLiteral("A"), 0, 3), Swimlane::make(QStringLiteral("B"), 3, 1),
                       Swimlane::make(QStringLiteral("C"), 4, 2)};
        Ops::setCollapsed(m, {s}, true);
        Grouping::Drop drop;
        const ChartModel moved = movedByLanes(m, s, 2, &drop);
        for (int i = 0; i < moved.swimlanes.size(); ++i) {
            QVERIFY(moved.swimlanes[i].rows >= 1);
            if (i > 0)
                QCOMPARE(moved.swimlanes[i].row, moved.swimlanes[i - 1].end());
        }
        QCOMPARE(lanesOf(moved, {ids[0], ids[3], ids[4]}), (QStringList{"A", "C", "C"}));
    }

    void swimlaneSortingStaysWithinEachLane()
    {
        auto [m, ids] = laneChart();
        for (int i = 0; i < ids.size(); ++i)
            m.find(ids[i])->start = kMonday.addDays(10 - i);
        Ops::sortRowsByStart(m);
        QCOMPARE(rowsOf(m, ids), (QList<int>{1, 0, 4, 3, 2, 5}));
        QCOMPARE(spans(m), (Spans{{0, 2}, {2, 3}}));
    }

    void swimlaneRemovingEmptyRowsLeavesAnEmptyLaneOne()
    {
        auto [m, ids] = laneChart();
        Ops::deleteItems(m, {ids[0], ids[2], ids[3], ids[4]});
        QVERIFY(Ops::removeEmptyRows(m));
        QCOMPARE(spans(m), (Spans{{0, 1}, {1, 1}}));
        QCOMPARE(rowsOf(m, {ids[1], ids[5]}), (QList<int>{0, 2}));
        QVERIFY(!Ops::removeEmptyRows(m));
    }

    // Adding.
    void swimlaneGoesRoundWhatsSelected()
    {
        auto [m, ids] = laneChart();
        m.swimlanes.clear();
        const QUuid s = Ops::group(m, {ids[1], ids[2]});
        Scheduler::normalize(m);
        const QUuid id = m.addSwimlane({s});
        QCOMPARE(spans(m), (Spans{{1, 3}}));
        QCOMPARE(m.findSwimlane(id)->name, QStringLiteral("Swimlane"));
        m.addSwimlane();
        QCOMPARE(spans(m), (Spans{{1, 3}, {7, 3}}));
        QCOMPARE(laneNames(m), (QStringList{"Swimlane", "Swimlane-1"}));
        QCOMPARE(m.swimlanes[0].themeColor, ThemeColor::palette(0));
        QCOMPARE(m.swimlanes[1].themeColor, ThemeColor::palette(1));
    }

    void swimlanePartOfALaneSplitsIt()
    {
        auto [m, ids] = laneChart();
        m.addSwimlane({ids[3]});
        QCOMPARE(spans(m), (Spans{{0, 2}, {2, 1}, {3, 2}}));
        QCOMPARE(m.swimlanes[2].name, QStringLiteral("Swimlane"));
        // From its first row, it takes only what's selected.
        m.addSwimlane({ids[0]});
        QCOMPARE(spans(m), (Spans{{0, 1}, {1, 1}, {2, 1}, {3, 2}}));
        QCOMPARE(m.swimlanes[1].name, QStringLiteral("Design"));
        QCOMPARE(rowsOf(m, ids), (QList<int>{0, 1, 2, 3, 4, 5}));
    }

    void swimlaneWithALaneSelectedAnEmptyOneGoesBeneath()
    {
        for (const bool whole : {false, true}) {
            auto [m, ids] = laneChart();
            if (whole)
                m.addSwimlane({ids[0], ids[1]});
            else
                m.addSwimlane({}, m.swimlanes[0].id);
            QCOMPARE(spans(m), (Spans{{0, 2}, {2, 3}, {5, 3}}));
            QCOMPARE(rowsOf(m, ids), (QList<int>{0, 1, 5, 6, 7, 8}));
        }
    }

    void swimlanePhasesBecomeLanes()
    {
        ChartModel m = ChartModel::makeNew(kMonday);
        m.items.clear();
        const QUuid loose = task(m, 0, 1, 0).id, a = task(m, 0, 5, 2).id, b = task(m, 5, 5, 5).id;
        const QUuid a2 = task(m, 1, 5, 4).id;
        const QUuid one = Ops::group(m, {a, a2});
        const QUuid b2 = task(m, 6, 5, 7).id;
        const QUuid two = Ops::group(m, {b, b2});
        Scheduler::normalize(m);
        m.find(one)->name = QStringLiteral("Design");
        m.find(two)->name = QStringLiteral("Build");
        const QVector<GanttItem> before = m.items;
        QVERIFY(m.canMakeSwimlanesFromPhases());
        m.makeSwimlanesFromPhases();
        QVERIFY(!m.canMakeSwimlanesFromPhases());
        QCOMPARE(laneNames(m), (QStringList{"Design", "Build"}));
        QVERIFY(m.items == before);
        QCOMPARE(lanesOf(m, {loose}), QStringList{""});
        for (const Swimlane &lane : m.swimlanes)
            QCOMPARE(std::count_if(m.items.cbegin(), m.items.cend(), [&](const GanttItem &it) { return lane.contains(it.row); }), 3);
        const Spans settled = spans(m);
        Scheduler::normalize(m);
        QCOMPARE(spans(m), settled);
    }

    void swimlaneMixedPhasesAreBroughtTogether()
    {
        ChartModel m = ChartModel::makeNew(kMonday);
        m.items.clear();
        QList<QUuid> ids;
        for (int i = 0; i < 6; ++i)
            ids << (i < 2 ? summary(m, i) : task(m, i, 5, i)).id;
        // Rows: A, B, a, b, loose, a.
        for (const auto &[child, parent] : {std::pair(2, 0), std::pair(3, 1), std::pair(5, 0)})
            Ops::setParent(m, ids[child], ids[parent]);
        m.makeSwimlanesFromPhases();
        QCOMPARE(rowsOf(m, ids), (QList<int>{0, 3, 1, 4, 5, 2}));
        QCOMPARE(spans(m), (Spans{{0, 3}, {3, 2}}));
        QCOMPARE(lanesOf(m, {ids[4]}), QStringList{""});
    }

    // Changing.
    void swimlaneWithAnotherBeneathPushesIt()
    {
        auto [m, ids] = laneChart();
        const QUuid design = m.swimlanes[0].id;
        m.resizeSwimlane(design, 4);
        QCOMPARE(spans(m), (Spans{{0, 4}, {4, 3}}));
        QCOMPARE(rowsOf(m, ids), (QList<int>{0, 1, 4, 5, 6, 7}));
        // No further up than the last row in use.
        m.resizeSwimlane(design, 1);
        QCOMPARE(spans(m), (Spans{{0, 2}, {2, 3}}));
        QCOMPARE(rowsOf(m, ids), (QList<int>{0, 1, 2, 3, 4, 5}));
    }

    void swimlaneOtherwiseOnlyItsEdgeMoves()
    {
        auto [m, ids] = laneChart();
        const QList<int> rows{0, 1, 2, 3, 4, 5};
        const QUuid build = m.swimlanes[1].id;
        m.resizeSwimlane(build, 5);
        QCOMPARE(spans(m), (Spans{{0, 2}, {2, 5}}));
        QCOMPARE(rowsOf(m, ids), rows);
        m.resizeSwimlane(build, 1);
        QCOMPARE(spans(m), (Spans{{0, 2}, {2, 1}}));
        QCOMPARE(rowsOf(m, ids), rows);
        m.removeSwimlane(m.swimlanes[0].id);
        m.swimlanes.prepend(Swimlane::make(QStringLiteral("Top"), 0, 1));
        m.resizeSwimlane(m.swimlanes[0].id, 9); // as far as the next
        QCOMPARE(spans(m), (Spans{{0, 2}, {2, 1}}));
    }

    void swimlaneMovesWithItsContents()
    {
        auto [m, ids] = laneChart();
        for (int i = 2; i < 6; ++i)
            m.items[i].row += 1; // a row in none between them
        m.swimlanes[1].row = 3;
        const QUuid build = m.swimlanes[1].id;
        m.moveSwimlane(build, 0);
        QCOMPARE(laneNames(m), (QStringList{"Build", "Design"}));
        QCOMPARE(spans(m), (Spans{{0, 3}, {4, 2}}));
        QCOMPARE(rowsOf(m, ids), (QList<int>{4, 5, 0, 1, 2, 6}));
        m.moveSwimlane(build, 1);
        QCOMPARE(rowsOf(m, ids), (QList<int>{0, 1, 3, 4, 5, 6}));
        QVERIFY(!m.moveSwimlane(build, 5));
    }

    void swimlaneDragsAreTheSameCommands()
    {
        const ChartModel m = laneChart().m;
        const ChartMetrics cm = ChartMetrics::forModel(m);
        const double row = cm.rowHeight;
        const QUuid design = m.swimlanes[0].id, build = m.swimlanes[1].id;
        using SwimlaneLayout::Grab;
        QVERIFY(!SwimlaneLayout::drag(m, cm, design, Grab::Heading, row));
        const auto down = SwimlaneLayout::drag(m, cm, design, Grab::Heading, row * 2);
        QVERIFY(down && down->kind == ChartCommand::Kind::MoveSwimlane && down->swimlane == design && down->amount == 1);
        const auto up = SwimlaneLayout::drag(m, cm, build, Grab::Heading, -row * 1.5);
        QVERIFY(up && up->kind == ChartCommand::Kind::MoveSwimlane && up->swimlane == build && up->amount == 0);
        QVERIFY(!SwimlaneLayout::drag(m, cm, design, Grab::Edge, row * 0.4));
        const auto edge = SwimlaneLayout::drag(m, cm, design, Grab::Edge, row * 1.6);
        QVERIFY(edge && edge->kind == ChartCommand::Kind::ResizeSwimlane && edge->swimlane == design && edge->amount == 4);
    }

    void swimlaneCommandsNameTheirStepAndSkipNothing()
    {
        const auto [m, ids] = laneChart();
        const QUuid design = m.swimlanes[0].id;
        const auto deleted = ChartCommand::deleteSwimlane(design).run(m);
        QVERIFY(deleted);
        QCOMPARE(deleted->actionName, QStringLiteral("Delete Swimlane"));
        QCOMPARE(laneNames(deleted->chart), QStringList{"Build"});
        QCOMPARE(rowsOf(deleted->chart, ids), rowsOf(m, ids));
        QVERIFY(!ChartCommand::moveSwimlane(design, 0).run(m));
        QVERIFY(!ChartCommand::resizeSwimlane(design, 2).run(m));
        QVERIFY(!ChartCommand::swimlanesFromPhases().run(m));
        QCOMPARE(ChartCommand::addSwimlane({}).run(m)->chart.swimlanes.size(), 3);
    }

    void swimlaneSelectedIsLetGoWithIt()
    {
        Document doc(ChartProject::make(laneChart().m));
        const QUuid design = doc.model().swimlanes[0].id;
        doc.setSelection(Selection::ofSwimlane(design));
        doc.apply(QStringLiteral("Zoom"), [](ChartModel &m) { m.zoom = 1.5; });
        QCOMPARE(doc.selection(), Selection::ofSwimlane(design));
        doc.apply(QStringLiteral("Delete Swimlane"), [&](ChartModel &m) { m.removeSwimlane(design); });
        QVERIFY(doc.selection().isEmpty());
    }

    // On the page.
    void swimlaneHeadingsTakeRoomAtTheLeft()
    {
        ChartModel m = laneChart().m;
        const ChartMetrics cm = ChartMetrics::forModel(m);
        QCOMPARE(cm.swimlaneWidth, SwimlaneLayout::kMinWidth);
        QCOMPARE(cm.leadingWidth, SwimlaneLayout::kMinWidth + LabelColumn::kGap);
        m.swimlanes[0].name = QStringLiteral("Procurement and supplier management across every region");
        m.page.showsLabelColumn = true;
        const ChartMetrics wide = ChartMetrics::forModel(m);
        QCOMPARE(wide.swimlaneWidth, SwimlaneLayout::kMaxWidth);
        QCOMPARE(wide.leadingWidth, wide.swimlaneWidth + LabelColumn::layout(m, wide)->width() + LabelColumn::kGap);
        m.swimlanes.clear();
        m.page.showsLabelColumn = false;
        QCOMPARE(ChartMetrics::forModel(m).leadingWidth, 0.0);
    }

    void swimlaneNameWrapsAndEndsInAnEllipsis()
    {
        const QString name = QStringLiteral("Procurement and supplier management");
        const QStringList all = SwimlaneLayout::wrap(name, 12, 100, 9);
        QVERIFY(all.size() > 1);
        QCOMPARE(all.join(QLatin1Char(' ')), name);
        const QStringList one = SwimlaneLayout::wrap(name, 12, 100, 1);
        QCOMPARE(one.size(), 1);
        QVERIFY(one[0].endsWith(QStringLiteral("…")));
        const QString word = QStringLiteral("Donaudampfschifffahrtsgesellschaft");
        QCOMPARE(SwimlaneLayout::wrap(word, 12, 60, 9).join(QString()), word);
    }

    void swimlaneFoldedIsntDrawn()
    {
        ChartModel m = ChartModel::makeNew(kMonday);
        m.items.clear();
        const GanttItem s = summary(m, 0);
        child(m, s, 0, 5, 1);
        child(m, s, 0, 5, 2);
        m.swimlanes = {Swimlane::make(QStringLiteral("A"), 0, 2), Swimlane::make(QStringLiteral("B"), 2, 1)};
        Ops::setCollapsed(m, {s.id}, true);
        const ChartMetrics cm = ChartMetrics::forModel(m);
        const auto layout = SwimlaneLayout::layout(m, cm);
        QVERIFY(layout);
        QCOMPARE(layout->blocks.size(), 1);
        QCOMPARE(layout->blocks[0].name, QStringLiteral("A"));
        QCOMPARE(layout->blocks[0].rect.height(), cm.rowHeight);
    }

    void swimlanePictureShowsEveryLaneWhole()
    {
        auto [m, ids] = laneChart();
        m.addSwimlane({}, m.swimlanes[1].id);
        m.renameSwimlane(m.swimlanes[2].id, QStringLiteral("R&D"));
        const ChartMetrics cm = ChartMetrics::forModel(m);
        const QRectF whole = ChartPicture::contentRect(m, cm);
        QCOMPARE(whole.left(), 0.0);
        QVERIFY(whole.bottom() >= cm.yForRow(m.swimlanes[2].end()));
        const QByteArray picture = ChartPicture::data(m, ChartPicture::Format::Svg);
        QVERIFY(picture.contains(">Design<") && picture.contains(">R&amp;D<"));
        QVERIFY(!ChartPicture::data(m, ChartPicture::Format::Svg, {ids[0]}).contains(">Design<"));
    }

    void swimlaneColoursFollowTheTheme()
    {
        ChartModel m = laneChart().m;
        QVERIFY(Themes::matchesRgb(m.swimlaneColor(m.swimlanes[1]), m.theme.palette[1]));
        m.applyTheme(*ChartTheme::builtIn(QStringLiteral("blueprint")));
        QVERIFY(Themes::matchesRgb(m.swimlaneColor(m.swimlanes[1]), m.theme.palette[1]));
        m.setSwimlaneColor(m.swimlanes[1].id, ThemeColor::custom(), QColor(0x12, 0x34, 0x56));
        QVERIFY(Themes::matchesRgb(m.swimlaneColor(m.swimlanes[1]), QColor(0x12, 0x34, 0x56)));
    }

    // In the file.
    void swimlanesAreSavedOnlyWhenThereAreAny()
    {
        ChartModel m = laneChart().m;
        m.setSwimlaneColor(m.swimlanes[1].id, ThemeColor::custom(), QColor(0x12, 0x34, 0x56));
        ChartModel read = savedAndRead(m);
        for (Swimlane &l : read.swimlanes)
            l.source = {};
        QCOMPARE(read.swimlanes, m.swimlanes);
        // Taken off again, a chart that had them has no key either.
        ChartModel none = savedAndRead(m);
        none.swimlanes.clear();
        QVERIFY(!FileFormat::encode(ChartProject::make(none)).contains("swimlanes"));
        QVERIFY(!FileFormat::encode(ChartProject::make(ChartModel::makeNew(kMonday))).contains("swimlanes"));
    }

    void swimlaneBadOnesArePutRight()
    {
        ChartModel m = laneChart().m;
        m.swimlanes = {Swimlane::make(QStringLiteral("B"), 2, 4), Swimlane::make(QStringLiteral("A"), -1, 4),
                       Swimlane::make(QStringLiteral("C"), 9, 0)};
        const ChartModel read = savedAndRead(m);
        QCOMPARE(laneNames(read), (QStringList{"A", "B", "C"}));
        QCOMPARE(spans(read), (Spans{{0, 4}, {4, 2}, {9, 1}}));
    }

    // A lane this build doesn't wholly know keeps what it doesn't.
    void swimlaneLaterKeysSurvive()
    {
        QJsonObject root = QJsonDocument::fromJson(FileFormat::encode(ChartProject::make(laneChart().m))).object();
        const QByteArray lane = R"([{"id":"6F1B4A0E-3C1B-4C55-9D3B-0E2C8E0E7C11","name":"A","row":0,"rows":2,"sublanes":["x"]}])";
        std::function<QJsonValue(const QJsonValue &)> swap = [&](const QJsonValue &v) -> QJsonValue {
            if (v.isArray()) {
                QJsonArray out;
                for (const QJsonValue &e : v.toArray())
                    out.append(swap(e));
                return out;
            }
            if (!v.isObject())
                return v;
            QJsonObject o = v.toObject();
            for (auto it = o.begin(); it != o.end(); ++it)
                it.value() = it.key() == QLatin1String("swimlanes") ? QJsonValue(QJsonDocument::fromJson(lane).array()) : swap(it.value());
            return o;
        };
        root = swap(root).toObject();
        auto opened = FileFormat::decode(QJsonDocument(root).toJson(), QStringLiteral("test.gantt"));
        QVERIFY(opened.project);
        QCOMPARE(laneNames(opened.project->activeChart()), QStringList{"A"});
        opened.project->activeChart().renameSwimlane(opened.project->activeChart().swimlanes[0].id, QStringLiteral("B"));
        const QByteArray saved = FileFormat::encode(*opened.project);
        QVERIFY(saved.contains("sublanes") && saved.contains("6F1B4A0E-3C1B-4C55-9D3B-0E2C8E0E7C11"));
    }

    // The assistant.
    void swimlaneTheAssistantPutsWorkInLanes()
    {
        const auto [m, ids] = laneChart();
        const auto r = applyJson(QString::fromUtf8(kSwimlaneWork), m);
        const ChartModel &after = r.chart;
        QCOMPARE(r.report.applied, 5);
        QCOMPARE(r.report.problems, QStringList());
        QCOMPARE(lanesOf(after, {itemNamed(after, "Order").id, itemNamed(after, "Sketch").id, ids[5]}),
                 (QStringList{"Suppliers", "Design", "Build"}));
        QCOMPARE(lanesOf(after, ids.first(5)), lanesOf(m, ids.first(5)));
        QCOMPARE(after.swimlanes[2].themeColor, ThemeColor::palette(3));
        // Nobody shares a row.
        QCOMPARE(distinctRows(after), int(after.items.size()));
    }

    void swimlaneTheAssistantMovesAPhaseWhole()
    {
        auto [m, ids] = laneChart();
        const QUuid s = Ops::group(m, {ids[0], ids[1]});
        Scheduler::normalize(m);
        ChartModel after = applyJson(QStringLiteral(R"({"op":"updateItem","ref":"%1","lane":"Build"})").arg(m.find(s)->name), m).chart;
        Scheduler::normalize(after);
        QCOMPARE(lanesOf(after, QList<QUuid>{s} + ids), (QStringList{"Build", "Build", "Build", "Build", "Build", "Build", ""}));
        QCOMPARE(distinctRows(after), int(after.items.size()));
    }

    void swimlaneTheAssistantChangesAndDeletesThem()
    {
        const auto [m, ids] = laneChart();
        const ChartModel after = applyJson(QString::fromUtf8(kSwimlaneChanges), m).chart;
        QCOMPARE(laneNames(after), QStringList{"Delivery"});
        QCOMPARE(spans(after), (Spans{{0, 4}}));
        QCOMPARE(after.items.size(), ids.size());
        QVERIFY(after.swimlanes[0].themeColor.isCustom());
    }

    void swimlaneWhatCantBeDoneIsReported()
    {
        const ChartModel m = laneChart().m;
        const auto r = applyJson(QString::fromUtf8(kSwimlaneRefusals), m);
        QCOMPARE(r.chart.swimlanes, m.swimlanes);
        QCOMPARE(r.report.skipped, 4);
        QCOMPARE(r.report.problems.size(), 4);
    }

    void swimlaneTheAssistantSeesThem()
    {
        ChartModel m = laneChart().m;
        const QString id = m.swimlanes[0].id.toString(QUuid::WithoutBraces).toUpper();
        const QString json = AI::ChartSnapshot::encode(m).json;
        QVERIFY(json.contains(QStringLiteral("\"swimlanes\":[{\"")) && json.contains(QStringLiteral("\"lane\":\"Design\"")));
        QVERIFY(!json.contains(id));
        m.swimlanes[1].name = QStringLiteral("design");
        QVERIFY(AI::ChartSnapshot::encode(m).json.contains(id));
        m.swimlanes.clear();
        QVERIFY(!AI::ChartSnapshot::encode(m).json.contains(QStringLiteral("lane")));
        QVERIFY(PromptBuilder::chartGuide().contains(QStringLiteral("Swimlanes: a swimlane is a named band of rows")));
    }

    void swimlaneAnImportBringsNone()
    {
        const ChartModel m = laneChart().m;
        QVERIFY(ChartCommand::importChart(ChartModel::makeNew(kMonday)).run(m)->chart.swimlanes.isEmpty());
    }

    // PowerPoint slides (docs/spec/powerpoint.md): the Mac's PowerPointTests, case for case.

    void slideEveryPartIsThereAndWellFormed()
    {
        for (const ChartTheme &theme : ChartTheme::builtIn()) {
            const PptxPackage package = PptxChartRenderer::package(everythingChart(theme));
            QSet<QString> paths;
            QString types;
            for (const PptxPackage::Part &part : package.parts()) {
                paths << part.path;
                if (part.path == QLatin1String("[Content_Types].xml"))
                    types = part.content;
                QDomDocument read;
                QVERIFY2(bool(read.setContent(part.content)), qPrintable(part.path));
            }
            // What each part points at is in the package, and has a type.
            for (const PptxPackage::Part &part : package.parts()) {
                if (!part.path.endsWith(QLatin1String(".rels")))
                    continue;
                QDomDocument read;
                read.setContent(part.content);
                for (const QDomElement &e : SlideXml::all(read, QStringLiteral("Relationship"))) {
                    const QString path = QDir::cleanPath(part.path.section(QStringLiteral("_rels/"), 0, 0) + e.attribute(QStringLiteral("Target")));
                    QVERIFY2(paths.contains(path), qPrintable(part.path + QStringLiteral(" to ") + path));
                    QVERIFY(types.contains(QStringLiteral("PartName=\"/%1\"").arg(path)));
                }
            }
            QSet<QString> ids;
            const QList<QDomElement> shapes = SlideXml(package).all(QStringLiteral("p:cNvPr"));
            for (const QDomElement &e : shapes)
                ids << e.attribute(QStringLiteral("id"));
            QVERIFY(ids.size() > 50);
            QCOMPARE(ids.size(), shapes.size());
        }
    }

    // The archive is one `unzip` reads, and the same chart gives the same bytes.
    void slideTheFileUnzips()
    {
        const ChartModel m = plainSlideChart();
        const QByteArray data = PptxChartRenderer::package(m).data();
        QCOMPARE(data, PptxChartRenderer::package(m).data());
        QCOMPARE(data, ChartPicture::data(m, ChartPicture::Format::Pptx));
        QCOMPARE(PptxPackage::crc32("123456789"), 0xCBF43926u);
        if (QStandardPaths::findExecutable(QStringLiteral("unzip")).isEmpty())
            QSKIP("No unzip here to read the archive with");
        QTemporaryDir folder;
        QFile file(folder.filePath(QStringLiteral("Plan.pptx")));
        QVERIFY(file.open(QIODevice::WriteOnly));
        file.write(data);
        file.close();
        QCOMPARE(QProcess::execute(QStringLiteral("unzip"), {QStringLiteral("-q"), file.fileName(), QStringLiteral("-d"), folder.path()}), 0);
        QFile slide(folder.filePath(QStringLiteral("ppt/slides/slide1.xml")));
        QVERIFY(slide.open(QIODevice::ReadOnly));
        QVERIFY(slide.readAll().contains("<a:t>Design</a:t>"));
    }

    void slideTakesTheChartsFrame()
    {
        ChartModel m = plainSlideChart();
        QCOMPARE(PptxChartRenderer::package(m).size, QSizeF(960, 540));
        m.page.slideFrame = SlideFrame::Standard;
        const PptxPackage package = PptxChartRenderer::package(m);
        QCOMPARE(package.size, QSizeF(720, 540));
        bool found = false;
        for (const PptxPackage::Part &part : package.parts())
            found |= part.content.contains(QStringLiteral("<p:sldSz cx=\"9144000\" cy=\"6858000\"/>"));
        QVERIFY(found);
    }

    void slideEverythingIsWhereThePictureHasIt()
    {
        const ChartModel m = everythingChart();
        const SlideXml slide(m);
        const ChartMetrics cm = ChartPicture::make(m).metrics;
        for (const QString &name : {QStringLiteral("Design"), QStringLiteral("Build & <test>"), QStringLiteral("Write the handbook"), QStringLiteral("Launch"),
                                    QStringLiteral("Phase one"), QStringLiteral("Watch this"), QStringLiteral("Two\nlines"), QStringLiteral("Turned"),
                                    QStringLiteral("Box")}) {
            const QDomElement shape = slide.named(QString(name).replace(QLatin1Char('\n'), QLatin1Char(' ')), QStringLiteral("sp"));
            QVERIFY2(!shape.isNull(), qPrintable(name));
            QVERIFY2(isNear(SlideXml::frame(shape), onSlide(Geometry::frame(itemNamed(m, name), cm), m)), qPrintable(name));
        }
        // A label outside its shape is where the placement put it.
        const auto label = LabelPlacement::place(m, itemNamed(m, QStringLiteral("Launch")), cm);
        QVERIFY(label && !label->rect.isNull());
        QVERIFY(isNear(SlideXml::frame(slide.named(QStringLiteral("Launch – label"))), onSlide(label->rect, m)));
        // Nothing hangs off the slide but text at its edge.
        const QRectF page(-0.1, -0.1, 960.2, 540.2);
        for (const QDomElement &shape : slide.all(QStringLiteral("p:sp"))) {
            if (SlideXml::at(shape, QStringLiteral("p:nvSpPr/p:cNvSpPr")).hasAttribute(QStringLiteral("txBox")) || SlideXml::text(shape) == QLatin1String("Everything"))
                continue;
            const QRectF frame = SlideXml::frame(shape);
            QVERIFY2(frame.left() >= page.left() && frame.top() >= page.top() && frame.right() <= page.right() && frame.bottom() <= page.bottom(),
                     qPrintable(SlideXml::properties(shape).attribute(QStringLiteral("name"))));
        }
    }

    void slideAFoldedOrUnselectedItemIsntThere()
    {
        ChartModel m = plainSlideChart();
        const QUuid phase = slideItem(m, ItemKind::Summary, QStringLiteral("Phase"), 5, 0, 5).id;
        slideItem(m, ItemKind::Task, QStringLiteral("Folded away"), 6, 0, 5).parent = phase;
        QVERIFY(!SlideXml(m).named(QStringLiteral("Folded away")).isNull());
        m.find(phase)->isCollapsed = true;
        QVERIFY(SlideXml(m).named(QStringLiteral("Folded away")).isNull());

        const SlideXml one(m, {itemNamed(m, QStringLiteral("Build")).id});
        QVERIFY(!one.named(QStringLiteral("Build")).isNull());
        QVERIFY(one.named(QStringLiteral("Design")).isNull());
        QVERIFY(one.named(QStringLiteral("Design to Build")).isNull());
    }

    void slideEachObjectIsItsOwnKindOfShape()
    {
        const SlideXml slide(everythingChart());
        const auto preset = [&](const char *name) { return SlideXml::preset(slide.named(QString::fromUtf8(name), QStringLiteral("sp"))); };
        QCOMPARE(preset("Design"), QStringLiteral("roundRect"));
        QCOMPARE(preset("Launch"), QStringLiteral("triangle"));
        QCOMPARE(preset("Box"), QStringLiteral("rect"));
        // A bar's badges are in its group.
        QString badge;
        for (const QDomElement &e : SlideXml::all(slide.named(QStringLiteral("Design"), QStringLiteral("grpSp")), QStringLiteral("p:sp")))
            if (SlideXml::properties(e).attribute(QStringLiteral("name")) == QLatin1String("Ana Bell"))
                badge = SlideXml::preset(e);
        QCOMPARE(badge, QStringLiteral("ellipse"));
        QVERIFY(!slide.named(QStringLiteral("Phase one"), QStringLiteral("sp")).isNull() && preset("Phase one").isEmpty());
        QVERIFY(!slide.named(QStringLiteral("Watch this"), QStringLiteral("sp")).isNull() && preset("Watch this").isEmpty());
        QVERIFY(!slide.named(QStringLiteral("Onwards"), QStringLiteral("cxnSp")).isNull());
        QCOMPARE(SlideXml::transform(slide.named(QStringLiteral("Onwards"), QStringLiteral("grpSp"))).attribute(QStringLiteral("rot")), QStringLiteral("1200000"));
        QCOMPARE(SlideXml::transform(slide.named(QStringLiteral("Turned"))).attribute(QStringLiteral("rot")), QStringLiteral("19800000"));
        const SlideXml themed(everythingChart(*ChartTheme::builtIn(QStringLiteral("presentation"))));
        QCOMPARE(SlideXml::preset(themed.named(QStringLiteral("Launch"), QStringLiteral("sp"))), QStringLiteral("diamond"));
        // The legend stops the grid's lines, as it does on the page.
        QCOMPARE(SlideXml::at(slide.named(QStringLiteral("Legend"), QStringLiteral("grpSp")), QStringLiteral("p:sp/p:spPr/a:solidFill/a:schemeClr"))
                     .attribute(QStringLiteral("val")),
                 QStringLiteral("bg1"));
        // The title is a title, so the slide has a name in PowerPoint's outline.
        const QList<QDomElement> titles = slide.all(QStringLiteral("p:ph"));
        QCOMPARE(titles.size(), 1);
        QCOMPARE(titles.first().attribute(QStringLiteral("type")), QStringLiteral("title"));
        QCOMPARE(SlideXml::text(titles.first().parentNode().parentNode().parentNode().toElement()), QStringLiteral("Everything"));
        QCOMPARE(SlideXml::at(slide.named(QStringLiteral("Grid"), QStringLiteral("grpSp")), QStringLiteral("p:nvGrpSpPr/p:cNvGrpSpPr/a:grpSpLocks"))
                     .attribute(QStringLiteral("noMove")),
                 QStringLiteral("1"));
        QVERIFY(slide.all(QStringLiteral("p:pic")).isEmpty());
    }

    void slideABarHoldsItsLabelAndAGroupWhatGoesWithIt()
    {
        const QString sp = QStringLiteral("sp"), group = QStringLiteral("grpSp"), design = QStringLiteral("Design");
        ChartModel m = plainSlideChart();
        {
            const SlideXml slide(m);
            QCOMPARE(SlideXml::text(slide.named(design, sp)), design);
            QVERIFY(slide.named(design, group).isNull());
            // One that doesn't fit is beside its bar, and moves with it.
            QVERIFY(SlideXml::text(slide.named(kLongName, sp)).isEmpty());
            QCOMPARE(SlideXml::text(slide.named(kLongName + QStringLiteral(" – label"))), kLongName);
            QVERIFY(!slide.named(kLongName, group).isNull());
        }
        // Partly done, the label is on top of both shades of the bar.
        m.items[0].percentComplete = 0.5;
        {
            const SlideXml slide(m);
            QVERIFY(!slide.named(design, group).isNull());
            QVERIFY(SlideXml::text(slide.named(design, sp)).isEmpty());
            QCOMPARE(SlideXml::text(slide.named(QStringLiteral("Design – label"))), design);
            const QRectF bar = SlideXml::frame(slide.named(design, sp)), done = SlideXml::frame(slide.named(QStringLiteral("Design – done")));
            // Less what the bar's outline takes off it.
            QVERIFY(std::abs(done.width() - bar.width() / 2) < 1 && std::abs(done.bottom() - bar.bottom()) < 1);
        }
        // Paled over what's left, the label is in both its colours.
        m.applyTheme(*ChartTheme::builtIn(QStringLiteral("presentation")));
        m.resolveThemeColors();
        const SlideXml slide(m);
        QVERIFY(SlideXml::text(slide.named(design, sp)).isEmpty());
        const QDomElement label = slide.named(QStringLiteral("Design – label"));
        QCOMPARE(SlideXml::text(label), design);
        QCOMPARE(SlideXml::all(label, QStringLiteral("a:r")).size(), 2);
    }

    void slideNamesAreEscaped()
    {
        ChartModel m = plainSlideChart();
        const QString name = QStringLiteral("R&D \"<phase>\" %1");
        m.items[0].name = name + QChar(1);
        const QDomElement shape = SlideXml(m).named(name, QStringLiteral("sp"));
        QVERIFY(!shape.isNull());
        QCOMPARE(SlideXml::text(shape), name);
    }

    void slideAScreenReaderIsToldWhatABarIs()
    {
        ChartModel m = plainSlideChart();
        m.items[0].percentComplete = 0.6;
        const QLocale locale;
        const QString format = QStringLiteral("d MMM");
        QCOMPARE(SlideXml::properties(SlideXml(m).named(QStringLiteral("Design"), QStringLiteral("grpSp"))).attribute(QStringLiteral("descr")),
                 QStringLiteral("Task, %1 to %2, 60% complete").arg(locale.toString(kMonday, format), locale.toString(QDate(2026, 9, 30), format)));
    }

    void slideALinkIsAttachedAndBendsWhereTheChartDoes_data()
    {
        QTest::addColumn<DependencyType>("type");
        QTest::addColumn<int>("start");
        const QVector<QPair<const char *, DependencyType>> types{{"FS", DependencyType::FinishToStart}, {"SS", DependencyType::StartToStart},
                                                                 {"FF", DependencyType::FinishToFinish}, {"SF", DependencyType::StartToFinish}};
        for (const auto &[name, type] : types)
            for (int start : {14, 2})
                QTest::addRow("%s from day %d", name, start) << type << start;
    }
    void slideALinkIsAttachedAndBendsWhereTheChartDoes()
    {
        QFETCH(DependencyType, type);
        QFETCH(int, start);
        ChartModel m = plainSlideChart();
        m.items[1].start = kMonday.addDays(start);
        m.dependencies[0].type = type;
        const SlideXml slide(m);
        const QDomElement link = slide.named(QStringLiteral("Design to Build"), QStringLiteral("cxnSp"));
        QVERIFY(!link.isNull());
        const auto id = [&](const char *name) { return SlideXml::properties(slide.named(QLatin1String(name), QStringLiteral("sp"))).attribute(QStringLiteral("id")); };
        const QDomElement from = SlideXml::at(link, QStringLiteral("p:nvCxnSpPr/p:cNvCxnSpPr/a:stCxn")), to = SlideXml::at(link, QStringLiteral("p:nvCxnSpPr/p:cNvCxnSpPr/a:endCxn"));
        QCOMPARE(from.attribute(QStringLiteral("id")), id("Design"));
        QCOMPARE(to.attribute(QStringLiteral("id")), id("Build"));
        const bool fromFinish = type == DependencyType::FinishToStart || type == DependencyType::FinishToFinish;
        const bool toFinish = type == DependencyType::FinishToFinish || type == DependencyType::StartToFinish;
        QCOMPARE(from.attribute(QStringLiteral("idx")), fromFinish ? QStringLiteral("3") : QStringLiteral("1"));
        QCOMPARE(to.attribute(QStringLiteral("idx")), toFinish ? QStringLiteral("3") : QStringLiteral("1"));

        // Its own arithmetic, from PowerPoint's definition of the shape.
        const QRectF frame = SlideXml::frame(link);
        QVector<double> guides;
        for (const QDomElement &g : SlideXml::all(link, QStringLiteral("a:gd")))
            guides << g.attribute(QStringLiteral("fmla")).mid(4).toDouble() / 100000;
        const bool flipH = SlideXml::transform(link).hasAttribute(QStringLiteral("flipH")), flipV = SlideXml::transform(link).hasAttribute(QStringLiteral("flipV"));
        const auto x = [&](double share) { return flipH ? frame.right() - frame.width() * share : frame.left() + frame.width() * share; };
        const auto y = [&](double share) { return flipV ? frame.bottom() - frame.height() * share : frame.top() + frame.height() * share; };
        QPolygonF drawn;
        if (SlideXml::preset(link) == QLatin1String("bentConnector3")) {
            QCOMPARE(guides.size(), 1);
            drawn = {{x(0), y(0)}, {x(guides[0]), y(0)}, {x(guides[0]), y(1)}, {x(1), y(1)}};
        } else {
            QCOMPARE(SlideXml::preset(link), QStringLiteral("bentConnector5"));
            QCOMPARE(guides.size(), 3);
            drawn = {{x(0), y(0)}, {x(guides[0]), y(0)}, {x(guides[0]), y(guides[1])}, {x(guides[2]), y(guides[1])}, {x(guides[2]), y(1)}, {x(1), y(1)}};
        }
        const QPolygonF route = Geometry::dependencyPath(m, m.dependencies[0], ChartPicture::make(m).metrics);
        QCOMPARE(drawn.size(), route.size());
        for (int i = 0; i < drawn.size(); ++i)
            QVERIFY(QLineF(drawn[i], onSlide(QRectF(route[i], QSizeF()), m).topLeft()).length() < 0.05);
    }

    // Two bars finishing together: the link has no width of its own.
    void slideALinkStraightDownStillBends()
    {
        ChartModel m = plainSlideChart();
        m.items[1].start = kMonday;
        m.dependencies[0].type = DependencyType::FinishToFinish;
        QVERIFY(std::abs(SlideXml::frame(SlideXml(m).named(QStringLiteral("Design to Build"), QStringLiteral("cxnSp"))).width() - 1) < 0.01);
    }

    // An arrowhead is whichever of PowerPoint's three sizes, in line widths of two points at the
    // least, is nearest a link's eight points at the slide's scale, on both platforms.
    void slideAnArrowheadIsTheNearestSize()
    {
        for (const auto &[scale, size] : {std::pair(0.1, "sm"), std::pair(0.6, "sm"), std::pair(0.7, "med"), std::pair(0.98, "med"), std::pair(1.05, "lg"), std::pair(3.0, "lg")}) {
            PptxDrawing drawing(QRectF(0, 0, 100, 100), scale);
            const QString xml = drawing.line(QStringLiteral("Link"), QLineF(0, 0, 50, 0), {.width = 1.3, .head = PptxDrawing::ArrowHead::Triangle}).xml;
            QVERIFY2(xml.contains(QStringLiteral("len=\"%1\"").arg(QLatin1String(size))), qPrintable(QString::number(scale)));
        }
        // And a chart's links ask for that.
        const ChartModel m = plainSlideChart();
        const double scale = onSlide(QRectF(0, 0, 1, 1), m).width();
        PptxDrawing drawing(QRectF(0, 0, 100, 100), scale);
        const ChartRenderer::LinkLook look = ChartRenderer::linkLook(m.theme, false);
        const QString head = QStringLiteral("a:tailEnd");
        const QString xml = drawing.line(QStringLiteral("Link"), QLineF(0, 0, 50, 0), {.width = look.width, .head = PptxDrawing::ArrowHead::Triangle}).xml;
        const QString len = SlideXml::all(SlideXml(m).named(QStringLiteral("Design to Build")), head).value(0).attribute(QStringLiteral("len"));
        QVERIFY(!len.isEmpty() && xml.contains(QStringLiteral("len=\"%1\"").arg(len)));
    }

    void slideThePaletteIsTheDecksAndTheRestIsWrittenIn()
    {
        ChartModel m = plainSlideChart();
        m.items[1].themeColor = ThemeColor::custom();
        m.items[1].color = QColor(0x12, 0x34, 0x56);
        m.items[1].opacity = 0.5;
        m.items[2].themeColor = ThemeColor::palette(6);
        m.resolveThemeColors();
        const PptxPackage package = PptxChartRenderer::package(m);
        const SlideXml slide(package);
        for (const PptxPackage::Part &part : package.parts())
            if (part.path == QLatin1String("ppt/theme/theme1.xml")) {
                QVERIFY(part.content.contains(QStringLiteral("<a:accent1><a:srgbClr val=\"4A90D9\"/></a:accent1>")));
                QVERIFY(part.content.contains(QStringLiteral("<a:dk2><a:srgbClr val=\"3A3F4B\"/></a:dk2>")));
            }
        const auto fill = [&](const QString &name, const char *path) {
            return SlideXml::at(slide.named(name, QStringLiteral("sp")), QStringLiteral("p:spPr/a:solidFill/") + QLatin1String(path)).attribute(QStringLiteral("val"));
        };
        QCOMPARE(fill(QStringLiteral("Design"), "a:schemeClr"), QStringLiteral("accent1"));
        QCOMPARE(fill(QStringLiteral("Build"), "a:schemeClr"), QString());
        QCOMPARE(fill(QStringLiteral("Build"), "a:srgbClr"), QStringLiteral("123456"));
        QCOMPARE(fill(QStringLiteral("Build"), "a:srgbClr/a:alpha"), QStringLiteral("50000"));
        QCOMPARE(fill(kLongName, "a:schemeClr"), QString());
        QVERIFY(!fill(kLongName, "a:srgbClr").isEmpty());
        QCOMPARE(fill(QStringLiteral("Launch"), "a:schemeClr"), QStringLiteral("accent4"));
        // A bar's outline is a shade of the same accent.
        QCOMPARE(SlideXml::at(slide.named(QStringLiteral("Design"), QStringLiteral("sp")), QStringLiteral("p:spPr/a:ln/a:solidFill/a:schemeClr")).attribute(QStringLiteral("val")),
                 QStringLiteral("accent1"));
    }

    // A linked shade comes out as the chart's own, worked out as PowerPoint does.
    void slideALinkedShadeIsTheSameColour()
    {
        for (const ChartTheme &theme : ChartTheme::builtIn()) {
            const PptxColours colours(theme);
            for (const QColor &color : theme.palette.mid(0, 6)) {
                QVector<QColor> shades{Themes::mixed(color, Qt::white, 127 / 255.0)};
                for (int by : {120, 125, 130})
                    shades << color.darker(by);
                shades << color.lighter(150);
                for (const QColor &wanted : std::as_const(shades)) {
                    const QString xml = colours.shaded(color, wanted);
                    QVERIFY(xml.contains(QStringLiteral("schemeClr")));
                    const auto share = [&](const char *name, double otherwise) {
                        const QString start = QStringLiteral("<a:%1 val=\"").arg(QLatin1String(name));
                        const int at = int(xml.indexOf(start));
                        return at < 0 ? otherwise : xml.mid(at + start.size()).section(QLatin1Char('"'), 0, 0).toDouble() / 100000;
                    };
                    const double most = std::max({color.redF(), color.greenF(), color.blueF()}), least = std::min({color.redF(), color.greenF(), color.blueF()});
                    const double light = (most + least) / 2, spread = most - least, s = spread > 0 ? spread / (1 - std::abs(2 * light - 1)) : 0;
                    const double newLight = std::min(1.0, light * share("lumMod", 1) + share("lumOff", 0));
                    const double newSpread = std::min(1.0, s * share("satMod", 1)) * (1 - std::abs(2 * newLight - 1));
                    const auto shown = [&](double v) { return float(std::clamp(spread > 0 ? newLight + (v - light) / spread * newSpread : newLight, 0.0, 1.0)); };
                    QVERIFY2(Themes::matchesRgb(QColor::fromRgbF(shown(color.redF()), shown(color.greenF()), shown(color.blueF())), wanted, 0.006),
                             qPrintable(theme.name + QLatin1Char(' ') + color.name() + QLatin1Char(' ') + wanted.name()));
                }
            }
        }
    }

    void slideAChosenFontIsNamedAndTheSystemsIsnt()
    {
        ChartModel m = plainSlideChart();
        m.items[1].text.fontFamily = QStringLiteral("Georgia");
        const SlideXml slide(m);
        const auto face = [&](const char *name) {
            return SlideXml::all(slide.named(QLatin1String(name), QStringLiteral("sp")), QStringLiteral("a:latin")).value(0).attribute(QStringLiteral("typeface"));
        };
        QCOMPARE(face("Design"), QStringLiteral("+mn-lt"));
        QCOMPARE(face("Build"), QStringLiteral("Georgia"));
        QCOMPARE(PptxChartRenderer::package(m).theme.font, QStringLiteral("Arial"));
        m.theme.fontFamily = QStringLiteral("Avenir Next");
        QCOMPARE(PptxChartRenderer::package(m).theme.font, QStringLiteral("Avenir Next"));
    }

    // Finding by name and filtering (docs/spec/find-and-filter.md): the Mac's
    // FindAndFilterTests, case for case.
    void filterNamesMatchWhateverTheirCaseAndAccents()
    {
        FilterChart f;
        f.add("Rénovation", ItemKind::Text, 0, 1, 9);
        f.add("Paint box", ItemKind::Box, 0, 5, 9);
        f.add("Paint line", ItemKind::Separator, 0, 5, 10);
        const QStringList both{"Paint hall", "Paint kitchen"};
        QCOMPARE(f.found("PAINT"), both);
        QCOMPARE(f.found(" paint "), both);
        QCOMPARE(f.found("renov"), QStringList{QStringLiteral("Rénovation")});
        QCOMPARE(f.found("paint kit"), QStringList{"Paint kitchen"});
        QVERIFY(f.found("hall paint").isEmpty() && f.found("  ").isEmpty());
    }

    void filterEveryChoiceHasToBeMet()
    {
        FilterChart f;
        f.filter([&](ChartFilter &c) { c.resources = {f.ana}; });
        QCOMPARE(f.matching(), (QStringList{"Paint hall", "Fit units"}));
        f.filter([&](ChartFilter &c) { c.resources = {f.ana, f.ben}; });
        QCOMPARE(f.matching().size(), 4);
        f.filter([&](ChartFilter &c) { c.markers = {f.risk}; });
        QCOMPARE(f.matching(), QStringList{"Paint hall"});
        f.filter([&](ChartFilter &c) { c.text = "paint"; c.resources = {f.ben}; });
        QCOMPARE(f.matching(), QStringList{"Paint kitchen"});
        f.filter([&](ChartFilter &c) { c.text = "units"; c.markers = {f.risk}; });
        QVERIFY(f.matching().isEmpty() && f.seen().isEmpty());
    }

    // A summary's progress is its contents', so it's judged only with none.
    void filterStatusJudgesTheWork()
    {
        FilterChart f;
        f.add("Later", ItemKind::Summary, 30, 5, 9);
        // As though the plan had started nine days ago, on whatever weekday that was: with nobody
        // on it and no links, a weekend doesn't move anything (see Divergences to resolve).
        f.m.dependencies.clear();
        const qint64 shift = kMonday.daysTo(QDate::currentDate().addDays(-9));
        for (GanttItem &it : f.m.items) {
            it.start = it.start.addDays(shift);
            it.resourceIDs.clear();
        }
        f.named("Paint hall").percentComplete = 1;
        f.filter([](ChartFilter &c) { c.statuses = {ItemStatus::Complete}; });
        QCOMPARE(f.matching(), QStringList{"Paint hall"});
        f.filter([](ChartFilter &c) { c.statuses = {ItemStatus::Behind}; });
        QCOMPARE(f.matching(), QStringList{"Papier peint"});
        f.filter([](ChartFilter &c) { c.statuses = {ItemStatus::NotStarted}; });
        QCOMPARE(f.matching(), (QStringList{"Paint kitchen", "Fit units", "Handover", "Later"}));
    }

    void filterAMatchBringsTheSummariesRoundIt()
    {
        FilterChart f;
        f.filter([&](ChartFilter &c) { c.resources = {f.ana}; });
        QCOMPARE(f.seen(), (QStringList{"Decorating", "Paint hall", "Building", "Kitchen", "Fit units"}));
        // But one that matches doesn't bring what it holds.
        f.filter([](ChartFilter &c) { c.text = "kitchen"; });
        QCOMPARE(f.seen(), (QStringList{"Building", "Kitchen", "Paint kitchen"}));
        f.filter([](ChartFilter &c) { c.text = "decorating"; });
        QCOMPARE(f.seen(), QStringList{"Decorating"});
        f.filterOff();
        QCOMPARE(f.seen().size(), 8);
    }

    void filterRowsCloseUpAndNothingChangesRow()
    {
        FilterChart f;
        auto rows = [&] {
            QList<int> out;
            for (const GanttItem &it : f.m.items)
                out << it.row;
            return out;
        };
        const QList<int> before = rows();
        f.filter([&](ChartFilter &c) { c.resources = {f.ana}; });
        QCOMPARE(rows(), before);
        const Folding folding = Folding::compute(f.m);
        // Papier peint's, Paint kitchen's, the empty one, and Handover's.
        QCOMPARE(folding.rows, (QVector<int>{2, 5, 7, 8}));
        int lane = 0;
        for (const char *name : {"Decorating", "Paint hall", "Building", "Kitchen", "Fit units"})
            QCOMPARE(folding.laneOfRow(f.named(name).row), lane++);
    }

    // A long chart's page is shorter by the rows a filter closes up, down to a new chart's own
    // height, so scrolling doesn't end in empty rows.
    void filterShortensThePage()
    {
        FilterChart f;
        f.add("Far down", ItemKind::Task, 0, 5, 60);
        f.m.rowCount = 63;
        const double whole = ChartMetrics::forModel(f.m).height();
        f.filter([&](ChartFilter &c) { c.resources = {f.ana}; });
        const ChartMetrics cm = ChartMetrics::forModel(f.m);
        QVERIFY(cm.height() < whole / 2);
        QVERIFY(cm.height() >= ChartMetrics::forModel(ChartModel::makeNew(kMonday)).height());
    }

    // A match inside a collapsed summary shows, and it's still collapsed after.
    void filterCollapsingGivesWay()
    {
        FilterChart f;
        const QStringList collapsed{"Decorating", "Building", "Handover"};
        Ops::setCollapsed(f.m, {f.id("Decorating"), f.id("Building"), f.id("Kitchen")}, true);
        QCOMPARE(f.seen(), collapsed);
        f.filter([](ChartFilter &c) { c.text = "units"; });
        QCOMPARE(f.seen(), (QStringList{"Building", "Kitchen", "Fit units"}));
        QVERIFY(Folding::compute(f.m).hiddenIn.isEmpty());
        f.filterOff();
        QCOMPARE(f.seen(), collapsed);
    }

    void filterLinksShowWhenBothEndsDo()
    {
        FilterChart f;
        auto shown = [&] {
            const Folding folding = Folding::compute(f.m);
            return std::count_if(f.m.dependencies.cbegin(), f.m.dependencies.cend(), [&](const Dependency &d) { return folding.showsLink(d); });
        };
        QCOMPARE(shown(), 2);
        f.filter([&](ChartFilter &c) { c.resources = {f.ana}; });
        QCOMPARE(shown(), 0);
        f.filter([](ChartFilter &c) { c.text = "pa"; }); // Paint hall, Papier peint, Paint kitchen
        QCOMPARE(shown(), 1);
    }

    void filterNotesBoxesAndTimeBars()
    {
        FilterChart f;
        f.add("Trade show", ItemKind::TimeBar, 12, 0, 0);
        f.add("Loose", ItemKind::Text, 0, 1, 7);
        f.add("Line", ItemKind::Separator, 0, 1, 7);
        const QUuid glued = f.add("Ask her", ItemKind::Callout, 0, 1, 0);
        f.m.items.last().anchorItem = f.id("Paint hall");
        f.m.items.last().anchorOffset = QPointF(10, 30);
        const QUuid round = f.add("Round", ItemKind::Box, 0, 5, 1);
        f.m.items.last().heightRows = 2;
        const QUuid other = f.add("Other", ItemKind::Box, 0, 5, 5);
        f.m.items.last().heightRows = 1;
        f.filter([&](ChartFilter &c) { c.markers = {f.risk}; });
        const QStringList marked{"Ask her", "Decorating", "Paint hall", "Round", "Trade show"};
        QCOMPARE(f.seenSorted(), marked);
        // The box is as tall as what's left in it.
        const ChartMetrics cm = ChartMetrics::forModel(f.m);
        QCOMPARE(Geometry::frame(*f.m.find(round), cm).height(), cm.rowHeight);
        QVERIFY(Folding::compute(f.m).isHidden(other));
        // A note is found by its words, and brings what it's glued to.
        f.filter([](ChartFilter &c) { c.text = "ask"; });
        QCOMPARE(f.seenSorted(), marked);
        QCOMPARE(f.matching(), QStringList{"Ask her"});
        f.filter([](ChartFilter &c) { c.text = "loose"; });
        QCOMPARE(f.seenSorted(), (QStringList{"Loose", "Trade show"}));
        QVERIFY(!f.m.find(glued)->anchorItem.isNull());
    }

    void filterASwimlaneWithNothingShowingIsntDrawn()
    {
        FilterChart f;
        f.m.swimlanes = {Swimlane::make(QStringLiteral("Finishes"), 0, 3), Swimlane::make(QStringLiteral("Fabric"), 3, 5),
                         Swimlane::make(QStringLiteral("End"), 8, 1), Swimlane::make(QStringLiteral("Spare"), 9, 2)};
        f.filter([&](ChartFilter &c) { c.markers = {f.risk}; });
        const auto layout = SwimlaneLayout::layout(f.m, ChartMetrics::forModel(f.m));
        QVERIFY(layout);
        QStringList names;
        for (const auto &b : layout->blocks)
            names << b.name;
        QCOMPARE(names, (QStringList{"Finishes", "Spare"}));
    }

    // Unlike a collapsed summary, a filter doesn't answer for what it hides.
    void filterAHiddenDeadlineIsntDrawn()
    {
        FilterChart f;
        f.named("Paint hall").deadline = kMonday;
        f.named("Papier peint").deadline = kMonday;
        auto marks = [&] { return DeadlineMark::marks(f.m, ChartMetrics::forModel(f.m)).size(); };
        QCOMPARE(marks(), 2);
        f.filter([&](ChartFilter &c) { c.resources = {f.ana}; });
        QCOMPARE(marks(), 1);
    }

    void filterThePlansFiguresAreUnchanged()
    {
        FilterChart f;
        const auto critical = CriticalPathAnalysis::compute(f.m).criticalItems;
        const int days = f.named("Decorating").duration;
        auto findings = [&] {
            QStringList out;
            for (const auto &found : DesignReview::review(f.m).findings)
                out << found.detail;
            return out;
        };
        const QStringList reviewed = findings();
        f.filter([&](ChartFilter &c) { c.resources = {f.ana}; });
        Scheduler::normalize(f.m);
        QCOMPARE(CriticalPathAnalysis::compute(f.m).criticalItems, critical);
        QCOMPARE(f.named("Decorating").duration, days);
        QCOMPARE(findings(), reviewed);
    }

    void filterADragKeepsItsRow()
    {
        FilterChart f;
        f.filter([&](ChartFilter &c) { c.resources = {f.ana}; });
        const QUuid hall = f.id("Paint hall");
        Grouping::Drop drop;
        const ChartModel moved = Grouping::moved(f.m, {hall}, {hall}, {hall}, hall, 2, 3, &drop);
        QCOMPARE(moved.find(hall)->start, kMonday.addDays(2));
        for (const GanttItem &it : f.m.items)
            QCOMPARE(moved.find(it.id)->row, it.row);
    }

    void filterADragMovesTheSameDatesFilteredOrNot()
    {
        FilterChart f;
        const QUuid hall = f.id("Paint hall");
        auto dates = [&] {
            QList<std::pair<QDate, int>> out;
            for (const GanttItem &it : Grouping::moved(f.m, {hall}, {hall}, {hall}, hall, 4, 0, nullptr).items)
                out << std::pair(it.start, it.duration);
            return out;
        };
        const auto whole = dates();
        f.filter([&](ChartFilter &c) { c.resources = {f.ana}; });
        QCOMPARE(dates(), whole);
    }

    void filterWhatsBeingWorkedOnStaysInView()
    {
        FilterChart f;
        f.filter([&](ChartFilter &c) { c.resources = {f.ana}; });
        const ChartModel before = f.m;
        f.named("Fit units").resourceIDs = {f.ben};
        const QUuid units = f.id("Fit units"), added = f.add("New", ItemKind::Task, 0, 5, 9);
        f.m.keepInView(before);
        QCOMPARE(f.seen(), (QStringList{"Decorating", "Paint hall", "Building", "Kitchen", "Fit units", "New"}));
        QCOMPARE(f.matching(), QStringList{"Paint hall"});
        QCOMPARE(f.m.filter->also, (QSet<QUuid>{units, added}));
        // Asking the same again changes nothing, and asking something else starts afresh.
        ChartFilter same;
        same.resources = {f.ana};
        QVERIFY(!ChartCommand::setFilter(same).run(f.m));
        f.filter([&](ChartFilter &c) { c.resources = {f.ana}; c.text = "p"; });
        QCOMPARE(f.seen(), (QStringList{"Decorating", "Paint hall"}));
    }

    // The assistant's and gantlett-mcp's edits all settle here.
    void filterWhatABatchAddsIsInView()
    {
        FilterChart f;
        f.filter([&](ChartFilter &c) { c.markers = {f.risk}; });
        const ChartProject before = ChartProject::make(f.m);
        ChartProject after = before;
        f.add("Snagging", ItemKind::Task, 0, 5, 9);
        after.activeChart() = f.m;
        Anchors::settleChangedSheets(after, before);
        QCOMPARE(FilterChart::seenIn(after.activeChart()), (QStringList{"Decorating", "Paint hall", "Snagging"}));
    }

    void filterPicturesShowWhatsSeenAndTablesEverything()
    {
        FilterChart f;
        f.filter([&](ChartFilter &c) { c.resources = {f.ana}; });
        const QByteArray picture = ChartPicture::data(f.m, ChartPicture::Format::Svg);
        QVERIFY(picture.contains("Fit units") && !picture.contains("Papier peint") && !picture.contains("Handover"));
        const QByteArray csv = Interchange::encode(f.m, Interchange::Format::Csv);
        QVERIFY(csv.contains("Papier peint"));
    }

    void filterIsSavedWithItsChart()
    {
        FilterChart f;
        QVERIFY(!FileFormat::encode(ChartProject::make(f.m)).contains("\"filter\""));
        f.filter([&](ChartFilter &c) {
            c.text = "paint";
            c.resources = {f.ana};
            c.markers = {f.risk};
            c.statuses = {ItemStatus::Behind, ItemStatus::OnTrack};
        });
        f.m.filter->also = {f.id("Handover")};
        ChartModel read = savedAndRead(f.m);
        QCOMPARE(read.filter, f.m.filter);
        // Turned off again, a chart that had one has no key either.
        read.filter.reset();
        QVERIFY(!FileFormat::encode(ChartProject::make(read)).contains("\"filter\""));
    }

    // Just as the Mac writes it: the keys, the statuses' names and order, and upper-case ids.
    void filterIsTheMacsJson()
    {
        const QByteArray json = R"({"also":["0B1B4A0E-3C1B-4C55-9D3B-0E2C8E0E7C11"],"markers":["6F1B4A0E-3C1B-4C55-9D3B-0E2C8E0E7C11"],)"
                                R"("resources":["1F1B4A0E-3C1B-4C55-9D3B-0E2C8E0E7C11","AF1B4A0E-3C1B-4C55-9D3B-0E2C8E0E7C11"],)"
                                R"("statuses":["complete","onTrack","behind","notStarted"],"text":"paint"})";
        const auto f = ChartFilter::fromJson(QJsonDocument::fromJson(json).object());
        QVERIFY(f && f->statuses.size() == 4 && f->resources.size() == 2);
        QCOMPARE(QJsonDocument(f->toJson()).toJson(QJsonDocument::Compact), json);
    }

    // What a later build might write: ignored where it isn't understood, and never fatal.
    void filterThisBuildDoesntUnderstand()
    {
        auto read = [](const char *json) { return ChartFilter::fromJson(QJsonDocument::fromJson(json).object()); };
        QCOMPARE(read(R"({"statuses": ["behind", "blocked"]})")->statuses, QSet<ItemStatus>{ItemStatus::Behind});
        QVERIFY(!read(R"({"resources": "everyone"})") && !read(R"({"also": ["nobody"]})"));
        FilterChart f;
        f.m.filter = read(R"({"dates": "this week"})");
        QVERIFY(!f.m.isFiltered());
        QCOMPARE(f.seen().size(), 8);
        Scheduler::normalize(f.m);
        QVERIFY(FileFormat::encode(ChartProject::make(f.m)).contains("this week"));
    }

    void filterForgetsWhatsDeleted()
    {
        FilterChart f;
        f.filter([&](ChartFilter &c) { c.resources = {f.ana}; c.markers = {f.risk}; });
        f.m.removeMarker(f.risk);
        Scheduler::normalize(f.m);
        ChartFilter left;
        left.resources = {f.ana};
        QCOMPARE(f.m.filter, std::optional(left));
        f.m.removeResource(f.ana);
        Scheduler::normalize(f.m);
        QVERIFY(!f.m.filter);
    }

    void filterATemplateAndAnImportLeaveItBehind()
    {
        FilterChart f;
        f.filter([&](ChartFilter &c) { c.resources = {f.ana}; });
        // One read from a file has the key in its source too.
        const ChartProject blank = Templates::withoutRecord(ChartProject::make(savedAndRead(f.m)));
        QVERIFY(!blank.activeChart().filter && !FileFormat::encode(blank).contains("\"filter\""));
        const auto imported = ChartCommand::importChart(ChartModel::makeNew(kMonday)).run(f.m);
        QVERIFY(imported && !imported->chart.filter);
    }

    void findGoesRoundInReadingOrder()
    {
        FilterChart f;
        f.add("Paint door", ItemKind::Task, 20, 2, 1);
        std::reverse(f.m.items.begin(), f.m.items.end());
        const QUuid hall = f.id("Paint hall"), door = f.id("Paint door"), kitchen = f.id("Paint kitchen"), none;
        auto next = [&](const QUuid &from, bool backwards = false, bool orStay = false) {
            return ChartFind::next(QStringLiteral("paint"), f.m, from, backwards, orStay);
        };
        QCOMPARE(ChartFind::matches(QStringLiteral("paint"), f.m), (QList<QUuid>{hall, door, kitchen}));
        QVERIFY(next(none) == hall && next(hall) == door && next(door) == kitchen && next(kitchen) == hall);
        QVERIFY(next(none, true) == kitchen && next(hall, true) == kitchen && next(kitchen, true) == door);
        QCOMPARE(next(door, false, true), door);
        // From something that doesn't match itself.
        const QUuid paper = f.id("Papier peint");
        QVERIFY(next(paper, false, true) == kitchen && next(paper, true) == door);
        QVERIFY(ChartFind::next(QStringLiteral("zebra"), f.m, hall).isNull());
    }

    void findGoingToWhatsHiddenShowsIt()
    {
        FilterChart f;
        const QUuid units = f.id("Fit units");
        QVERIFY(!ChartCommand::reveal({units}).run(f.m));
        Ops::setCollapsed(f.m, {f.id("Decorating"), f.id("Building"), f.id("Kitchen")}, true);
        const auto opened = ChartCommand::reveal({units}).run(f.m);
        QVERIFY(opened);
        QCOMPARE(opened->actionName, QStringLiteral("Show Item"));
        QCOMPARE(FilterChart::seenIn(opened->chart),
                 (QStringList{"Decorating", "Building", "Kitchen", "Paint kitchen", "Fit units", "Handover"}));

        f.filter([&](ChartFilter &c) { c.markers = {f.risk}; });
        f.m = ChartCommand::reveal({units}).run(f.m)->chart;
        QCOMPARE(f.seen(), (QStringList{"Decorating", "Paint hall", "Building", "Kitchen", "Fit units"}));
        // The summaries it's in weren't opened for good.
        QVERIFY(f.named("Kitchen").isCollapsed);
        QCOMPARE(f.m.filter->also, QSet<QUuid>{units});
    }
};

int main(int argc, char *argv[])
{
    // The assistant's chart state carries the design review, which measures labels, and text
    // measurement needs a QGuiApplication: the offscreen platform gives it one with no display.
    // On Windows the offscreen platform finds no fonts, so the native one stands in, as it
    // does for gantlett-mcp; it opens no windows here.
#ifdef Q_OS_WIN
    qputenv("QT_QPA_PLATFORM", "windows");
#else
    qputenv("QT_QPA_PLATFORM", "offscreen");
#endif
    QGuiApplication app(argc, argv);
    TestModel test;
    return QTest::qExec(&test, argc, argv);
}
#include "tst_model.moc"
