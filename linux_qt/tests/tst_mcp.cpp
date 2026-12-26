// gantlett-mcp's tools and protocol: the same cases as the Mac's gantlett-mcp/Tests.
#include "mcp/ChartTools.h"
#include "mcp/McpServer.h"
#include "model/FileFormat.h"
#include "model/Folding.h"

#include <QFile>
#include <QGuiApplication>
#include <QJsonArray>
#include <QJsonDocument>
#include <QTemporaryDir>
#include <QTest>

namespace {

const QString kSample = QStringLiteral(GANTLETT_SAMPLES_DIR "/Autonomous Vehicle Retrofit.gantt");

QJsonObject object(const ChartTools::Outcome &outcome)
{
    if (outcome.isError)
        qWarning().noquote() << outcome.text;
    return QJsonDocument::fromJson(outcome.text.toUtf8()).object();
}

QJsonArray items(const QJsonObject &read)
{
    return read.value(QStringLiteral("chart_state")).toObject().value(QStringLiteral("items")).toArray();
}

QByteArray contents(const QString &path)
{
    QFile file(path);
    return file.open(QIODevice::ReadOnly) ? file.readAll() : QByteArray();
}

QJsonObject op(std::initializer_list<QPair<QString, QJsonValue>> fields)
{
    QJsonObject o;
    for (const auto &[key, value] : fields)
        o.insert(key, value);
    return o;
}

} // namespace

class TestMcp : public QObject
{
    Q_OBJECT

    QTemporaryDir m_themes;

private slots:
    // An empty saved-themes library for the whole run, so a machine's own
    // saved themes never reach the snapshots these tests read.
    void initTestCase()
    {
        QVERIFY(m_themes.isValid());
        qputenv("GANTLETT_THEMES_DIR", m_themes.path().toUtf8());
    }

    void createReadEditRoundTrip()
    {
        QTemporaryDir scratch;
        const QString path = scratch.filePath(QStringLiteral("Plan.gantt"));
        const QJsonObject created = object(ChartTools::call(QStringLiteral("create_chart"),
                                                            {{"path", path}, {"tab_name", QStringLiteral("Launch")}}));
        const QString revision = created.value(QStringLiteral("revision")).toString();
        QVERIFY(!revision.isEmpty());
        QVERIFY(items(created).isEmpty());
        QCOMPARE(created.value(QStringLiteral("created")).toBool(), true);

        const QJsonArray operations{
            op({{"op", "addItem"}, {"key", "design"}, {"kind", "task"}, {"name", "Design"}, {"durationWeeks", 3}}),
            op({{"op", "addItem"}, {"key", "build"}, {"kind", "task"}, {"name", "Build"}, {"durationWeeks", 6}}),
            op({{"op", "addDependency"}, {"from", "design"}, {"to", "build"}}),
        };
        const QJsonObject edit = object(ChartTools::call(
            QStringLiteral("edit_chart"),
            {{"path", path}, {"revision", revision}, {"summary", QStringLiteral("Design then build")}, {"operations", operations}}));
        QCOMPARE(edit.value(QStringLiteral("applied")).toInt(), 3);
        QCOMPARE(edit.value(QStringLiteral("written")).toBool(), true);
        QCOMPARE(edit.value(QStringLiteral("summary")).toString(), QStringLiteral("Design then build"));
        const QJsonArray changes = edit.value(QStringLiteral("changes")).toArray();
        QCOMPARE(changes.size(), 3);
        QCOMPARE(changes[0].toString(), QStringLiteral("Add task “Design”"));
        QCOMPARE(changes[2].toString(), QStringLiteral("Link “Design” → “Build” (finish to start)"));
        QVERIFY(edit.value(QStringLiteral("revision")).toString() != revision);

        const QJsonObject read = object(ChartTools::call(QStringLiteral("read_chart"), {{"path", path}}));
        QCOMPARE(read.value(QStringLiteral("revision")).toString(), edit.value(QStringLiteral("revision")).toString());
        QHash<QString, QJsonObject> byName;
        for (const QJsonValue &v : items(read))
            byName.insert(v.toObject().value(QStringLiteral("name")).toString(), v.toObject());
        // The dependency pushed Build to Design's finish, as a drag would.
        QCOMPARE(byName["Design"].value(QStringLiteral("durationDays")).toDouble(), 21.0);
        QCOMPARE(byName["Build"].value(QStringLiteral("startDay")).toDouble(),
                 byName["Design"].value(QStringLiteral("startDay")).toDouble() + 21);
        const QJsonArray tabs = read.value(QStringLiteral("chart_state")).toObject().value(QStringLiteral("tabs")).toArray();
        QCOMPARE(tabs.first().toObject().value(QStringLiteral("name")).toString(), QStringLiteral("Launch"));

        // The file is an ordinary chart the app opens.
        const FileFormat::LoadResult project = FileFormat::load(path);
        QVERIFY(project.project);
        QCOMPARE(project.project->activeChart().items.size(), 2);
        QCOMPARE(project.project->activeChart().dependencies.size(), 1);
    }

    void deadlinesAreSetAndRead()
    {
        QTemporaryDir scratch;
        const QString path = scratch.filePath(QStringLiteral("Plan.gantt"));
        const QJsonObject created = object(ChartTools::call(QStringLiteral("create_chart"), {{"path", path}}));
        const QJsonObject edit = object(ChartTools::call(
            QStringLiteral("edit_chart"),
            {{"path", path}, {"revision", created.value(QStringLiteral("revision"))},
             {"operations", QJsonArray{op({{"op", "addItem"}, {"kind", "task"}, {"name", "Build"}, {"startDate", "2026-09-21"},
                                           {"durationDays", 5}, {"deadline", "2026-09-23"}})}}}));
        QCOMPARE(edit.value(QStringLiteral("written")).toBool(), true);
        const QJsonObject item = items(object(ChartTools::call(QStringLiteral("read_chart"), {{"path", path}}))).first().toObject();
        QCOMPARE(item.value(QStringLiteral("deadline")).toString(), QStringLiteral("2026-09-23"));
        QCOMPARE(item.value(QStringLiteral("daysPastDeadline")).toInt(), 2);
        QCOMPARE(item.value(QStringLiteral("slackDays")).toInt(), -2);
    }

    void repeatsAreSetAndRead()
    {
        QTemporaryDir scratch;
        const QString path = scratch.filePath(QStringLiteral("Plan.gantt"));
        const QJsonObject created = object(ChartTools::call(QStringLiteral("create_chart"), {{"path", path}}));
        const QJsonObject edit = object(ChartTools::call(
            QStringLiteral("edit_chart"),
            {{"path", path}, {"revision", created.value(QStringLiteral("revision"))},
             {"operations", QJsonArray{op({{"op", "addItem"}, {"kind", "task"}, {"name", "Steering"}, {"startDate", "2026-09-21"},
                                           {"durationDays", 1}, {"repeats", "every 2 weeks until 2026-11-02"}})}}}));
        QCOMPARE(edit.value(QStringLiteral("written")).toBool(), true);
        const QJsonObject item = items(object(ChartTools::call(QStringLiteral("read_chart"), {{"path", path}}))).first().toObject();
        QCOMPARE(item.value(QStringLiteral("repeats")).toString(), QStringLiteral("every 2 weeks until 2026-11-02"));
        QCOMPARE(item.value(QStringLiteral("occurrences")).toInt(), 4);
        QCOMPARE(item.value(QStringLiteral("lastOccurrence")).toString(), QStringLiteral("2026-11-02"));
    }

    void aStaleRevisionChangesNothing()
    {
        QTemporaryDir scratch;
        const QString path = scratch.filePath(QStringLiteral("Plan.gantt"));
        const QJsonObject created = object(ChartTools::call(QStringLiteral("create_chart"), {{"path", path}}));
        const QByteArray before = contents(path);
        const ChartTools::Outcome outcome = ChartTools::call(
            QStringLiteral("edit_chart"),
            {{"path", path}, {"revision", QStringLiteral("0000000000000000")},
             {"operations", QJsonArray{op({{"op", "addItem"}, {"kind", "task"}, {"name", "Late"}})}}});
        QVERIFY(outcome.isError);
        QVERIFY(outcome.text.contains(QStringLiteral("has changed since")));
        QCOMPARE(contents(path), before);
        QVERIFY(created.value(QStringLiteral("revision")).toString() != QStringLiteral("0000000000000000"));
    }

    // A chart with a filter on is read and edited whole, and what's added to it is in view.
    void aFilteredChartIsEditedWhole()
    {
        QTemporaryDir scratch;
        const QString path = scratch.filePath(QStringLiteral("Plan.gantt"));
        auto add = [&](const QJsonValue &revision, std::initializer_list<const char *> names) {
            QJsonArray operations;
            for (const char *name : names)
                operations << op({{"op", "addItem"}, {"kind", "task"}, {"name", name}});
            return object(ChartTools::call(QStringLiteral("edit_chart"),
                                           {{"path", path}, {"revision", revision}, {"operations", operations}}));
        };
        add(object(ChartTools::call(QStringLiteral("create_chart"), {{"path", path}})).value(QStringLiteral("revision")),
            {"Paint hall", "Fit units"});
        ChartProject project = *FileFormat::load(path).project;
        ChartFilter filter;
        filter.text = QStringLiteral("paint");
        project.activeChart().filter = filter;
        QVERIFY(FileFormat::save(path, project).isEmpty());

        const QJsonObject read = object(ChartTools::call(QStringLiteral("read_chart"), {{"path", path}}));
        QCOMPARE(items(read).size(), 2);
        QCOMPARE(add(read.value(QStringLiteral("revision")), {"Snagging"}).value(QStringLiteral("written")).toBool(), true);
        const ChartModel edited = FileFormat::load(path).project->activeChart();
        QVERIFY(edited.isFiltered());
        const Folding folding = Folding::compute(edited);
        QStringList seen;
        for (const GanttItem &it : edited.items)
            if (!folding.isHidden(it.id))
                seen << it.name;
        QCOMPARE(seen, (QStringList{"Paint hall", "Snagging"}));
    }

    void deletingManyItemsWaitsForConfirmation()
    {
        QTemporaryDir scratch;
        const QString path = scratch.filePath(QStringLiteral("Sample.gantt"));
        QVERIFY(QFile::copy(kSample, path));
        const QJsonObject read = object(ChartTools::call(QStringLiteral("read_chart"), {{"path", path}}));
        const QString revision = read.value(QStringLiteral("revision")).toString();
        QVERIFY(!revision.isEmpty());
        QJsonArray deletions;
        for (int n = 1; n <= 6; ++n)
            deletions << op({{"op", "deleteItem"}, {"ref", QStringLiteral("#%1").arg(n)}});

        const ChartTools::Outcome refused =
            ChartTools::call(QStringLiteral("edit_chart"), {{"path", path}, {"revision", revision}, {"operations", deletions}});
        QVERIFY(refused.isError);
        QVERIFY(refused.text.contains(QStringLiteral("confirm_destructive")));
        QCOMPARE(object(ChartTools::call(QStringLiteral("read_chart"), {{"path", path}})).value(QStringLiteral("revision")).toString(),
                 revision);

        const QJsonObject confirmed = object(ChartTools::call(
            QStringLiteral("edit_chart"),
            {{"path", path}, {"revision", revision}, {"operations", deletions}, {"confirm_destructive", true}}));
        QCOMPARE(confirmed.value(QStringLiteral("written")).toBool(), true);
        QVERIFY(confirmed.contains(QStringLiteral("note")));
        QCOMPARE(items(object(ChartTools::call(QStringLiteral("read_chart"), {{"path", path}}))).size(), items(read).size() - 6);
    }

    void problemsAreReportedAndTheRestLands()
    {
        QTemporaryDir scratch;
        const QString path = scratch.filePath(QStringLiteral("Plan.gantt"));
        const QString revision =
            object(ChartTools::call(QStringLiteral("create_chart"), {{"path", path}})).value(QStringLiteral("revision")).toString();
        const QJsonObject edit = object(ChartTools::call(
            QStringLiteral("edit_chart"),
            {{"path", path}, {"revision", revision},
             {"operations", QJsonArray{op({{"op", "addItem"}, {"kind", "task"}, {"name", "Real"}}),
                                       op({{"op", "updateItem"}, {"ref", "#99"}, {"name", "Ghost"}}),
                                       op({{"op", "notAnOperation"}})}}}));
        QCOMPARE(edit.value(QStringLiteral("applied")).toInt(), 1);
        QCOMPARE(edit.value(QStringLiteral("skipped")).toInt(), 2);
        const QJsonArray problems = edit.value(QStringLiteral("problems")).toArray();
        const auto mentions = [&](const QString &s) {
            for (const QJsonValue &p : problems)
                if (p.toString().contains(s))
                    return true;
            return false;
        };
        QVERIFY(mentions(QStringLiteral("couldn't be read")));
        QVERIFY(mentions(QStringLiteral("#99")));
    }

    void anEditThatChangesNothingIsNotWritten()
    {
        QTemporaryDir scratch;
        const QString path = scratch.filePath(QStringLiteral("Plan.gantt"));
        const QString revision =
            object(ChartTools::call(QStringLiteral("create_chart"), {{"path", path}})).value(QStringLiteral("revision")).toString();
        const QByteArray before = contents(path);
        const ChartTools::Outcome outcome = ChartTools::call(
            QStringLiteral("edit_chart"),
            {{"path", path}, {"revision", revision}, {"operations", QJsonArray{op({{"op", "deleteItem"}, {"ref", "#1"}})}}});
        const QJsonObject edit = QJsonDocument::fromJson(outcome.text.toUtf8()).object();
        QVERIFY(outcome.isError); // nothing applied, and a problem to say why
        QCOMPARE(edit.value(QStringLiteral("written")).toBool(true), false);
        QCOMPARE(edit.value(QStringLiteral("revision")).toString(), revision);
        QCOMPARE(contents(path), before);
    }

    void tabsAreNamedByHandleOrName()
    {
        const FileFormat::LoadResult loaded = FileFormat::load(kSample);
        QVERIFY(loaded.project);
        const ChartProject &project = *loaded.project;
        QVERIFY(project.sheets.size() >= 2);
        const ChartSheet &second = project.sheets[1];
        QCOMPARE(ChartTools::resolveTab(QStringLiteral("$2"), project), second.id);
        QCOMPARE(ChartTools::resolveTab(second.name.toUpper(), project), second.id);
        QCOMPARE(ChartTools::resolveTab(QJsonValue(), project), project.activeSheetID);
        bool threw = false;
        try {
            ChartTools::resolveTab(QStringLiteral("No Such Tab"), project);
        } catch (const ChartTools::Error &e) {
            threw = e.message.contains(QStringLiteral("$1"));
        }
        QVERIFY(threw);
    }

    void pathsMustBeAbsolute()
    {
        QVERIFY(ChartTools::call(QStringLiteral("read_chart"), {{"path", "Plan.gantt"}}).text.contains(QStringLiteral("relative path")));
        QVERIFY(ChartTools::call(QStringLiteral("create_chart"), {{"path", "/tmp/Plan.txt"}}).text.contains(QStringLiteral(".gantt extension")));
        QVERIFY(ChartTools::call(QStringLiteral("read_chart"), {}).isError);
    }

    void exportsBothFormats()
    {
        const ChartTools::Outcome csv = ChartTools::call(QStringLiteral("export_chart"), {{"path", kSample}, {"format", "csv"}});
        QVERIFY(!csv.isError);
        QVERIFY(csv.text.startsWith(QStringLiteral("ID,")));
        const ChartTools::Outcome xml = ChartTools::call(QStringLiteral("export_chart"), {{"path", kSample}, {"format", "MSPDI"}});
        QVERIFY(xml.text.contains(QStringLiteral("<Project")));
        QVERIFY(ChartTools::call(QStringLiteral("export_chart"), {{"path", kSample}, {"format", "pdf"}}).isError);

        QTemporaryDir scratch;
        const QString out = scratch.filePath(QStringLiteral("plan.csv"));
        QVERIFY(!ChartTools::call(QStringLiteral("export_chart"), {{"path", kSample}, {"format", "csv"}, {"output_path", out}}).isError);
        QVERIFY(QFile::exists(out));
        QVERIFY(ChartTools::call(QStringLiteral("export_chart"), {{"path", kSample}, {"format", "csv"}, {"output_path", out}}).isError);

        // A slide isn't text, so it's only ever written to a file.
        const ChartTools::Outcome unsaid = ChartTools::call(QStringLiteral("export_chart"), {{"path", kSample}, {"format", "pptx"}});
        QVERIFY(unsaid.isError);
        QVERIFY(unsaid.text.contains(QStringLiteral("output_path")));
        const QString deck = scratch.filePath(QStringLiteral("plan.pptx"));
        QVERIFY(!ChartTools::call(QStringLiteral("export_chart"), {{"path", kSample}, {"format", "pptx"}, {"output_path", deck}}).isError);
        QFile written(deck);
        QVERIFY(written.open(QIODevice::ReadOnly));
        QVERIFY(written.readAll().startsWith("PK"));
    }

    // MARK: - Protocol

    void handshakeNegotiatesTheVersion()
    {
        const McpServer server;
        const auto reply = [&](const QJsonObject &message) {
            const auto line = server.handle(QString::fromUtf8(QJsonDocument(message).toJson(QJsonDocument::Compact)));
            return line ? QJsonDocument::fromJson(line->toUtf8()).object() : QJsonObject();
        };
        const QJsonObject known = reply({{"jsonrpc", "2.0"}, {"id", 1}, {"method", "initialize"},
                                         {"params", QJsonObject{{"protocolVersion", "2025-06-18"}, {"capabilities", QJsonObject()}}}});
        const QJsonObject result = known.value(QStringLiteral("result")).toObject();
        QCOMPARE(result.value(QStringLiteral("protocolVersion")).toString(), QStringLiteral("2025-06-18"));
        QVERIFY(result.value(QStringLiteral("capabilities")).toObject().contains(QStringLiteral("tools")));
        QVERIFY(result.value(QStringLiteral("instructions")).toString().contains(QStringLiteral("read_chart")));

        const QJsonObject unknown = reply({{"jsonrpc", "2.0"}, {"id", 2}, {"method", "initialize"},
                                           {"params", QJsonObject{{"protocolVersion", "1999-01-01"}}}});
        QCOMPARE(unknown.value(QStringLiteral("result")).toObject().value(QStringLiteral("protocolVersion")).toString(),
                 McpServer::supportedProtocolVersions().first());
        QVERIFY(!server.handle(QStringLiteral(R"({"jsonrpc":"2.0","method":"notifications/initialized"})")));
    }

    void listsAndCallsTools()
    {
        const McpServer server;
        const auto reply = [&](const QJsonObject &message) {
            const auto line = server.handle(QString::fromUtf8(QJsonDocument(message).toJson(QJsonDocument::Compact)));
            return line ? QJsonDocument::fromJson(line->toUtf8()).object() : QJsonObject();
        };
        const QJsonObject list = reply({{"jsonrpc", "2.0"}, {"id", "a"}, {"method", "tools/list"}});
        QCOMPARE(list.value(QStringLiteral("id")).toString(), QStringLiteral("a"));
        const QJsonArray tools = list.value(QStringLiteral("result")).toObject().value(QStringLiteral("tools")).toArray();
        QSet<QString> names;
        QJsonObject edit;
        for (const QJsonValue &t : tools) {
            names.insert(t.toObject().value(QStringLiteral("name")).toString());
            if (t.toObject().value(QStringLiteral("name")).toString() == QLatin1String("edit_chart"))
                edit = t.toObject();
        }
        QCOMPARE(names, ChartTools::names());
        QVERIFY(edit.value(QStringLiteral("description")).toString().contains(QStringLiteral("Relationship types")));
        const QJsonObject properties = edit.value(QStringLiteral("inputSchema")).toObject().value(QStringLiteral("properties")).toObject();
        QVERIFY(properties.value(QStringLiteral("operations")).toObject().contains(QStringLiteral("items")));

        const QJsonObject call = reply({{"jsonrpc", "2.0"}, {"id", 3}, {"method", "tools/call"},
                                        {"params", QJsonObject{{"name", "read_chart"}, {"arguments", QJsonObject{{"path", kSample}}}}}});
        QCOMPARE(call.value(QStringLiteral("result")).toObject().value(QStringLiteral("isError")).toBool(true), false);
        QCOMPARE(call.value(QStringLiteral("id")).toInt(), 3);

        const QJsonObject bad = reply({{"jsonrpc", "2.0"}, {"id", 4}, {"method", "tools/call"},
                                       {"params", QJsonObject{{"name", "delete_everything"}}}});
        QCOMPARE(bad.value(QStringLiteral("error")).toObject().value(QStringLiteral("code")).toInt(), -32602);
        const QJsonObject missing = reply({{"jsonrpc", "2.0"}, {"id", 5}, {"method", "resources/list"}});
        QCOMPARE(missing.value(QStringLiteral("error")).toObject().value(QStringLiteral("code")).toInt(), -32601);
        QVERIFY(server.handle(QStringLiteral("not json")).value_or(QString()).contains(QStringLiteral("-32700")));
    }
};

int main(int argc, char *argv[])
{
    // As gantlett-mcp itself runs: a QGuiApplication for text measurement, with no display.
#ifdef Q_OS_WIN
    qputenv("QT_QPA_PLATFORM", "windows");
#else
    qputenv("QT_QPA_PLATFORM", "offscreen");
#endif
    QGuiApplication app(argc, argv);
    TestMcp test;
    return QTest::qExec(&test, argc, argv);
}

#include "tst_mcp.moc"
