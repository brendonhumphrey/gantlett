// Excel workbooks, CSV's table rules, and importing a file again: the cases and fixtures of the
// Mac's ExcelImportTests and FileImportTests, on the workbooks in samples/excel and on tables
// both platforms' tests share word for word. What the window does with them is here too.
#include "model/FileFormat.h"
#include "model/FileImport.h"
#include "model/Operations.h"
#include "model/Scheduler.h"
#include "model/ZipReader.h"
#include "render/PptxPackage.h"
#include "ui/Importer.h"
#include "ui/MainWindow.h"

#include <QAction>
#include <QElapsedTimer>
#include <QFile>
#include <QJsonArray>
#include <QLabel>
#include <QMenu>
#include <QMenuBar>
#include <QMessageBox>
#include <QPointer>
#include <QPushButton>
#include <QSettings>
#include <QTemporaryDir>
#include <QTest>
#include <QTimer>
#include <QUndoStack>

using namespace Interchange;

namespace {

QString samplePath(const QString &name) { return QStringLiteral(GANTLETT_SAMPLES_DIR "/excel/") + name + QStringLiteral(".xlsx"); }
QByteArray workbook(const QString &name)
{
    QFile f(samplePath(name));
    return f.open(QIODevice::ReadOnly) ? f.readAll() : QByteArray();
}

// A workbook of one sheet, for what no honest program writes.
QByteArray workbookOf(const QByteArray &sheet)
{
    const QByteArray office = "http://schemas.openxmlformats.org/officeDocument/2006/relationships";
    auto links = [&](const QVector<QPair<QByteArray, QByteArray>> &all) {
        QByteArray out = "<Relationships>";
        for (int i = 0; i < all.size(); ++i)
            out += "<Relationship Id=\"r" + QByteArray::number(i) + "\" Type=\"" + office + "/" + all[i].first + "\" Target=\"" + all[i].second + "\"/>";
        return out + "</Relationships>";
    };
    return PptxPackage::zip({
        {"_rels/.rels", links({{"officeDocument", "xl/workbook.xml"}})},
        {"xl/_rels/workbook.xml.rels", links({{"worksheet", "sheet.xml"}, {"sharedStrings", "strings.xml"}})},
        {"xl/workbook.xml", "<workbook xmlns:r=\"" + office + "\"><sheets><sheet name=\"S\" r:id=\"r0\"/></sheets></workbook>"},
        {"xl/strings.xml", "<sst></sst>"},
        {"xl/sheet.xml", sheet},
    });
}
QByteArray sheetOf(const QByteArray &rows) { return "<worksheet><sheetData>" + rows + "</sheetData></worksheet>"; }
QByteArray textRow(const QList<QByteArray> &cells)
{
    QByteArray out = "<row>";
    for (const QByteArray &c : cells)
        out += "<c t=\"inlineStr\"><is><t>" + c + "</t></is></c>";
    return out + "</row>";
}

QString message(const QByteArray &data, qint64 unpackedLimit = Xlsx::kUnpackedLimit)
{
    QString error;
    Xlsx::read(data, error, {}, unpackedLimit);
    return error.isEmpty() ? QStringLiteral("read") : error;
}

Project readCsv(const QByteArray &csv)
{
    QString error;
    const Project p = Csv::read(csv, error);
    return error.isEmpty() ? p : Project();
}
QStringList names(const Project &p)
{
    QStringList out;
    for (const Task &t : p.tasks)
        out << t.name;
    return out;
}
Task taskNamed(const Project &p, const QString &name)
{
    for (const Task &t : p.tasks)
        if (t.name == name)
            return t;
    return {};
}

const QByteArray kHeader = "ID,Name,Type,Outline Level,Start,Finish,Work (hours),% Complete,Resources,Predecessors,Notes,Baseline Start,Baseline Finish,Deadline,Marker: Late,Marker: Risk (Low / High),Marker note: Risk,Repeats\n";
const QByteArray kDesign = "2,Design,Task,2,2026-01-05,2026-01-09,,10,Alice,,First,2026-01-05,2026-01-08,2026-01-20,,Low,Why,every week for 1 time";
const QByteArray kTable = kHeader
    + "1,Phase,Summary,1,2026-01-05,2026-01-16,,,,,,,,,,,,\n" + kDesign
    + "\n3,Build,Task,2,2026-01-12,2026-01-16,,0,Bob,2FS,,,,,,,,\n"
      "4,Ship,Milestone,1,2026-01-19,2026-01-19,,0,,3FS,,,,,,,,";

ImportedPlan planOf(const QByteArray &data, Format f = Format::Csv)
{
    const PlanResult r = plan(data, f);
    if (!r.plan)
        qFatal("%s", qPrintable(r.error));
    return *r.plan;
}

QByteArray replaced(QByteArray in, const QByteArray &was, const QByteArray &now)
{
    if (!in.contains(was))
        qFatal("nothing to replace");
    return in.replace(was, now);
}

// A document with a file imported into it, and importing others.
struct Fixture {
    ChartProject project = ChartProject::make(ChartModel::makeNew(QDate(2026, 1, 5)));
    QUuid connection;

    explicit Fixture(const QByteArray &data = kTable, Format f = Format::Csv, const QString &name = QStringLiteral("Plan.csv"))
    {
        connection = FileImport::replace(project, project.activeSheetID, planOf(data, f), name);
        project.syncTabNames();
    }
    ChartModel &chart() { return project.activeChart(); }
    GanttItem &named(const QString &name)
    {
        for (GanttItem &it : chart().items)
            if (it.name == name)
                return it;
        qFatal("no %s", qPrintable(name));
    }
    GanttItem &row(const QString &key)
    {
        for (GanttItem &it : chart().items)
            if (it.external && it.external->id == key)
                return it;
        qFatal("no row %s", qPrintable(key));
    }
    FileImport::Result update(const QByteArray &data, Format f = Format::Csv)
    {
        return FileImport::update(project, project.activeSheetID, connection, planOf(data, f), QStringLiteral("Plan.csv"));
    }
    // An edit, settled as the window settles one.
    void edit(const std::function<void(ChartModel &)> &change)
    {
        const ChartProject before = project;
        change(chart());
        Scheduler::normalize(chart());
        External::settleDismissed(project, before);
    }
    void edit(const QString &name, const std::function<void(GanttItem &)> &change)
    {
        edit([&](ChartModel &) { change(named(name)); });
    }
    QJsonObject values(const GanttItem &it)
    {
        return FileImport::values(it, chart(), [&](const GanttItem &each) {
            return each.external && each.external->connection == connection ? each.external->id : QString();
        });
    }
    QJsonObject values(const QString &name) { return values(named(name)); }
    QStringList span(const QString &name)
    {
        const QJsonObject v = values(name);
        return {v[QStringLiteral("start")].toString(), v[QStringLiteral("finish")].toString()};
    }
    QSet<QUuid> ids(const QStringList &names)
    {
        QSet<QUuid> out;
        for (const QString &n : names)
            out.insert(named(n).id);
        return out;
    }
};

QSet<QUuid> setOf(const QVector<QUuid> &ids) { return {ids.begin(), ids.end()}; }
QStringList span(const char *start, const char *finish) { return {QString::fromLatin1(start), QString::fromLatin1(finish)}; }

// A window, with what its question says and the answer it gets.
struct Window {
    MainWindow w;
    Importer *importer = w.findChild<Importer *>();
    QString asked;
    QStringList buttons;
    QString preselected;

    Document *doc() { return w.document(); }
    // Runs `act`, pressing the button named if a question comes up.
    void during(const std::function<void()> &act, const QString &press)
    {
        asked.clear();
        buttons.clear();
        QTimer::singleShot(0, importer, [&, press] {
            auto *box = qobject_cast<QMessageBox *>(QApplication::activeModalWidget());
            if (!box)
                return;
            asked = box->text() + QLatin1Char('\n') + box->informativeText();
            preselected = box->defaultButton() ? box->defaultButton()->text() : QString();
            QAbstractButton *chosen = nullptr;
            for (QAbstractButton *b : box->buttons()) {
                buttons << b->text().remove(QLatin1Char('&'));
                if (buttons.last() == press)
                    chosen = b;
            }
            chosen ? chosen->click() : box->reject();
        });
        act();
        QCoreApplication::processEvents();
    }
    void import(const QString &path, const QString &press = {}) { during([&] { importer->importFile(path); }, press); }
    void update(const QString &press = {}) { during([&] { importer->update(); }, press); }
    QAction *updateAction()
    {
        for (QMenu *menu : w.menuBar()->findChildren<QMenu *>())
            for (QAction *a : menu->actions())
                if (a->text().startsWith(QLatin1String("&Update from")))
                    return a;
        return nullptr;
    }
    const GanttItem *named(const QString &name)
    {
        for (const GanttItem &it : doc()->model().items)
            if (it.name == name)
                return &it;
        return nullptr;
    }
};

} // namespace

class TestImport : public QObject
{
    Q_OBJECT

    QTemporaryDir m_dir;
    // A copy of a sample, under a name of its own, replacing any there.
    QString copyAs(const QString &sample, const QString &name)
    {
        const QString to = m_dir.filePath(name);
        QFile::remove(to);
        return QFile::copy(samplePath(sample), to) ? to : QString();
    }

private slots:
    void initTestCase()
    {
        // Nothing here touches the person's own preferences.
        QSettings::setDefaultFormat(QSettings::IniFormat);
        QSettings::setPath(QSettings::IniFormat, QSettings::UserScope, m_dir.path());
        QCoreApplication::setOrganizationName(QStringLiteral("GantlettTests"));
        QVERIFY(QSettings().fileName().startsWith(m_dir.path()));
    }

    // ---- Excel workbooks -----------------------------------------------------------------

    // The same plan however it was written: by the script, and by LibreOffice from that.
    void aWorkbookBecomesAPlan_data()
    {
        QTest::addColumn<QString>("name");
        QTest::newRow("script") << "plan";
        QTest::newRow("LibreOffice") << "plan-libreoffice";
    }
    void aWorkbookBecomesAPlan()
    {
        QFETCH(QString, name);
        QString error;
        const Project p = Xlsx::read(workbook(name), error);
        QCOMPARE(error, QString());
        // Neither the hidden sheet before it nor the one with no table.
        QCOMPARE(p.sheet, QStringLiteral("Plan"));
        QCOMPARE(names(p), (QStringList{"Design", "Research", "Prototype", "Build", "Implement", "Write help", "Launch"}));
        for (int i = 0; i < p.tasks.size(); ++i)
            QCOMPARE(p.tasks[i].key, QString::number(i + 1));
        QCOMPARE(p.keyProblem, QString());
        QCOMPARE(p.leftOut, QStringList{"Total"});
        auto days = [&](const char *n) {
            const Task t = taskNamed(p, QLatin1String(n));
            return QStringList{t.start.toString(Qt::ISODate), t.finish.toString(Qt::ISODate)};
        };
        QCOMPARE(days("Research"), span("2026-01-05", "2026-01-09"));  // a formula's stored answer
        QCOMPARE(days("Prototype"), span("2026-01-12", "2026-01-16")); // a format of the workbook's own
        QCOMPARE(days("Implement"), span("2026-01-19", "2026-02-01")); // "2 weeks"
        QCOMPARE(days("Design"), span("2026-01-05", "2026-01-16"));    // from what it holds
        QCOMPARE(days("Launch"), span("2026-02-02", "2026-02-02"));    // typed, no duration
        QCOMPARE(taskNamed(p, "Launch").kind, ItemKind::Milestone);
        QCOMPARE(taskNamed(p, "Research").percentComplete, 100.0);
        QCOMPARE(taskNamed(p, "Prototype").percentComplete, 50.0);
        QCOMPARE(taskNamed(p, "Prototype").resourceNames, QStringList{"Alice"}); // merged down
        QCOMPARE(taskNamed(p, "Implement").resourceNames, (QStringList{"Bob", "Carol"}));
        QCOMPARE(taskNamed(p, "Prototype").predecessors, (QVector<Predecessor>{{"2", DependencyType::FinishToStart}}));
        QCOMPARE(taskNamed(p, "Prototype").notes, QStringLiteral("Two rounds"));

        ChartModel m = planOf(workbook(name), Format::Xlsx).chart;
        QCOMPARE(m.items[0].kind, ItemKind::Summary);
        QCOMPARE(m.items[1].parent, m.items[0].id);
        QVERIFY(m.items[6].parent.isNull());
        QCOMPARE(m.dependencies.size(), 4);
    }

    void datesAreCountedFrom1904WhenTheWorkbookSaysSo()
    {
        QString error;
        const Project p = Xlsx::read(workbook("plan-1904"), error);
        QCOMPARE(p.tasks.size(), 1);
        QCOMPARE(p.tasks[0].start, QDate(2026, 1, 5));
        QCOMPARE(p.tasks[0].finish, QDate(2026, 1, 9));
    }

    void serialNumbersAreDays()
    {
        using Xlsx::day;
        QCOMPARE(day(1), QDate(1900, 1, 1));
        QCOMPARE(day(59), QDate(1900, 2, 28));
        QCOMPARE(day(61), QDate(1900, 3, 1));
        for (const double none : {60.0, 0.0, -1.0, 1e12}) // 29 February 1900 never was
            QVERIFY(!day(none).isValid());
        QCOMPARE(day(46027), QDate(2026, 1, 5));
        QCOMPARE(day(46027.99), QDate(2026, 1, 5));
        QCOMPARE(day(46026.9999999), QDate(2026, 1, 5));
        QCOMPARE(day(0, true), QDate(1904, 1, 1));
        QCOMPARE(day(44565, true), QDate(2026, 1, 5));
        QCOMPARE(day(2958465), QDate(9999, 12, 31));
    }

    void numberFormatsAreToldApart()
    {
        using S = Xlsx::NumberStyle;
        const QVector<QPair<QString, S>> styles{
            {"General", S::Plain}, {"0.00", S::Plain}, {"#,##0\\ \"days\"", S::Plain}, {"[Red]0;[Blue]0", S::Plain}, {"_-* #,##0_-", S::Plain},
            {"0%", S::Percent}, {"0.0%;[Red]-0.0%", S::Percent},
            {"yyyy-mm-dd", S::Date}, {"[$-409]d\\-mmm;@", S::Date}, {"mmm", S::Date}, {"dd/mm/yyyy hh:mm", S::Date},
            {"h:mm", S::Time}, {"[h]:mm:ss", S::Time}, {"mm:ss", S::Time}};
        for (const auto &[code, style] : styles)
            QVERIFY2(Xlsx::formatStyle(code) == style, qPrintable(code));
    }

    void cellsOfEveryKindAreRead()
    {
        const QByteArray rows = textRow({"Task", "Start", "Finish", "% Complete", "Work", "Marker: Late"})
            + "<row><c t=\"str\"><f>A()</f><v>One_x000D_</v></c><c><v>46027</v></c><c t=\"d\"><v>2026-01-09T00:00:00</v></c><c t=\"b\"><v>1</v></c><c><v>8</v></c><c t=\"b\"><v>1</v></c></row>"
              "<row r=\"9\"><c r=\"B9\"><v>46030</v></c><c r=\"A9\" t=\"inlineStr\"><is><t>Two</t></is></c><c r=\"C9\" t=\"e\"><v>#REF!</v></c><c r=\"F9\" t=\"b\"><v>0</v></c></row>";
        QString error;
        const auto tasks = Xlsx::read(workbookOf(sheetOf(rows)), error).tasks;
        QCOMPARE(error, QString());
        QCOMPARE(tasks.size(), 2);
        QCOMPARE(tasks[0].name, QStringLiteral("One"));
        QCOMPARE(tasks[1].name, QStringLiteral("Two"));
        QCOMPARE(tasks[0].finish, QDate(2026, 1, 9));
        QCOMPARE(tasks[0].percentComplete, 100.0);
        QCOMPARE(tasks[0].workHours, std::optional(8.0));
        QCOMPARE(tasks[0].markers.size(), 1);
        QVERIFY(tasks[1].markers.isEmpty());
        QCOMPARE(tasks[1].start, QDate(2026, 1, 8));
        QCOMPARE(tasks[1].finish, tasks[1].start); // an error is an empty cell
    }

    void whatCannotBeReadSaysWhy()
    {
        QVERIFY(message(workbook("formula-without-an-answer")).contains("The formula in cell E4 has no answer"));
        QVERIFY(message(QByteArray("\xD0\xCF\x11\xE0\xA1")).contains("password"));
        QVERIFY(message("ID,Name").contains(QStringLiteral("couldn’t be read")));
        QVERIFY(message(workbookOf(sheetOf(textRow({"Name", "Cost"})))).contains("no sheet with a table"));
        QVERIFY(message(workbookOf("<worksheet><sheetData>")).contains(QStringLiteral("couldn’t be read")));
    }

    void aDamagedOrGreedyArchiveIsRefused()
    {
        const QByteArray good = workbook("plan");
        QCOMPARE(message(good), QStringLiteral("read"));
        for (qsizetype length = 0; length < good.size(); length += 97)
            QVERIFY(message(good.left(length)) != QLatin1String("read"));
        QVERIFY(message(good, 3000).contains("too large"));
        // An archive that understates what it holds is stopped at what it said.
        QByteArray lying = PptxPackage::zip({{"a", QByteArray(5'000'000, '\0')}});
        lying.replace(lying.indexOf("PK\x01\x02") + 24, 4, QByteArray("\x0A\0\0\0", 4));
        ZipReader reader(lying, 1000);
        QVERIFY(!reader.file("a"));
        QCOMPARE(reader.problem(), ZipReader::Problem::Damaged);
        // Too many rows.
        const QByteArray rows = textRow({"Task", "Start"}) + textRow({"T", "2026-01-05"}).repeated(Xlsx::kRowLimit + 1);
        QVERIFY(message(workbookOf(sheetOf(rows))).contains("too large"));
    }

    // The port's own unpacking, since Qt's isn't bounded: every kind of block, on every level of
    // Qt's packing, and stopping where it's told.
    void unpackingIsExactAndBounded()
    {
        QByteArray varied;
        quint32 seed = 1;
        for (int i = 0; i < 200'000; ++i) {
            seed = seed * 1103515245 + 12345;
            varied += i % 1000 < 600 ? char('a' + i % 7) : char(seed >> 16);
        }
        for (const QByteArray &data : {QByteArray("a"), QByteArray("abcabcabcabcabc"), QByteArray(300'000, 'x'), varied})
            for (const int level : {0, 1, 6, 9}) {
                // Less Qt's length, and zlib's header and checksum.
                const QByteArray packed = qCompress(data, level).mid(6).chopped(4);
                const auto out = ZipReader::inflate(packed, data.size());
                QVERIFY(out && *out == data);
                const auto stopped = ZipReader::inflate(packed, 10);
                QVERIFY(stopped && (data.size() <= 10 || stopped->size() > 10));
                if (data.size() > 1000 && level > 0)
                    QVERIFY(stopped->size() <= 10 + 258);
                // Damage never reads or writes out of bounds, whatever it gives.
                for (qsizetype i = 0; i < std::min<qsizetype>(packed.size(), 300); ++i) {
                    QByteArray bad = packed;
                    bad[i] = char(bad[i] ^ (1 << (i % 8)));
                    (void)ZipReader::inflate(bad, 20'000);
                    if (i < packed.size() - 1)
                        QVERIFY(!ZipReader::inflate(packed.left(i), data.size()));
                }
            }
    }

    // Entities that expand without end, or that name a file, need a declaration no workbook has.
    void aDocumentTypeIsRefused()
    {
        const QByteArray bomb = "<!DOCTYPE x [<!ENTITY a \"aaaaaaaaaa\"><!ENTITY b \"&a;&a;&a;&a;\">]>";
        const QByteArray outside = "<!DOCTYPE x [<!ENTITY a SYSTEM \"file:///etc/hosts\">]>";
        const QByteArray plain = "<!DOCTYPE x>";
        for (const QByteArray &declaration : {bomb, outside, QByteArray(5000, ' ') + bomb, plain}) {
            const QByteArray rows = sheetOf(textRow({"Task", "Start"}) + textRow({declaration == plain ? "T" : "&a;", "2026-01-05"}));
            QVERIFY(message(workbookOf("<?xml version=\"1.0\"?>" + declaration + rows)).contains(QStringLiteral("couldn’t be read")));
        }
    }

    // ---- What CSV gained with it ---------------------------------------------------------

    void columnsAreNamedByTheirExactNamesFirst()
    {
        const Project p = readCsv("ID,Task Mode,Name,Total Cost,Start,Finish\n1,Auto,Alpha,9,2026-01-05,2026-01-09");
        QCOMPARE(names(p), QStringList{"Alpha"});
        QCOMPARE(p.tasks[0].finish, QDate(2026, 1, 9));
    }

    void predecessorsNameAnyID()
    {
        const auto tasks = readCsv("ID,Name,Start,Finish,Predecessors\nA-1,One,2026-01-05,2026-01-05,\nA-12,Two,2026-01-06,2026-01-06,A-1\nB,Three,2026-01-07,2026-01-07,A-12SS+2d; A-1FF").tasks;
        QCOMPARE(tasks[1].predecessors, (QVector<Predecessor>{{"A-1", DependencyType::FinishToStart}}));
        QCOMPARE(tasks[2].predecessors, (QVector<Predecessor>{{"A-12", DependencyType::StartToStart}, {"A-1", DependencyType::FinishToFinish}}));
    }

    void rowsNeedAnIDOfTheirOwnToBeKnownAgain()
    {
        QCOMPARE(readCsv("Name,Start\nA,2026-01-05").keyProblem, QStringLiteral("It has no ID column."));
        QCOMPARE(readCsv("ID,Name,Start\n1,A,2026-01-05\n,B,2026-01-05").keyProblem, QStringLiteral("“B” has no ID."));
        QCOMPARE(readCsv("ID,Name,Start\n1,A,2026-01-05\n1,B,2026-01-05").keyProblem, QStringLiteral("“A” and “B” have the same ID, 1."));
        QCOMPARE(readCsv("ID,Name,Start\n1,A,2026-01-05\n,Total,").keyProblem, QString()); // not imported, so not needed
        const auto tasks = readCsv("ID,Unique ID,Name,Start\n1,70,A,2026-01-05").tasks;
        QCOMPARE(tasks[0].key, QStringLiteral("70"));
        QCOMPARE(tasks[0].externalID, QStringLiteral("1"));
    }

    // ---- Importing a file again: the workbooks -------------------------------------------

    void importingRemembersTheRowsAndNothingAboutTheMachine()
    {
        Fixture f(workbook("plan"), Format::Xlsx, "plan.xlsx");
        const Connection *c = FileImport::connectionOn(f.project, f.project.activeSheetID);
        QVERIFY(c);
        QCOMPARE(c->name, QStringLiteral("plan.xlsx"));
        QCOMPARE(FileImport::sheetName(*c), QStringLiteral("Plan"));
        QCOMPARE(f.project.connections.size(), 1);
        for (const GanttItem &it : f.chart().items)
            QCOMPARE(it.external ? it.external->kind : QString(), QStringLiteral("row"));
        QCOMPARE(f.named("Prototype").external->id, QStringLiteral("3"));
        QCOMPARE(f.values("Prototype")["predecessors"].toArray(), QJsonArray{"2FS"});
        QCOMPARE(f.values("Prototype")["parent"].toString(), QStringLiteral("1"));

        // Saved, opened, and updated from the same file, it's unchanged: what was agreed
        // compares equal however JSON holds its numbers.
        const QByteArray data = FileFormat::encode(f.project);
        QVERIFY(!data.contains("/samples/") && !data.contains("/excel/"));
        const auto back = FileFormat::decode(data, "plan.gantt");
        QVERIFY(back.project);
        f.project = *back.project;
        QCOMPARE(f.update(workbook("plan"), Format::Xlsx), FileImport::Result());
        QCOMPARE(FileFormat::encode(f.project), data);
    }

    void theSameFileAgainChangesNothing_data()
    {
        QTest::addColumn<QString>("name");
        for (const char *n : {"plan", "plan-libreoffice", "plan-changed"})
            QTest::newRow(n) << QString::fromLatin1(n);
    }
    void theSameFileAgainChangesNothing()
    {
        QFETCH(QString, name);
        Fixture f(workbook(name), Format::Xlsx);
        const ChartProject before = f.project;
        QCOMPARE(f.update(workbook(name), Format::Xlsx), FileImport::Result());
        QVERIFY(f.project == before);
    }

    void aChangedWorkbookUpdatesTheChart()
    {
        Fixture f(workbook("plan"), Format::Xlsx);
        // Work done on the chart since.
        f.edit("Research", [](GanttItem &it) { it.notes = "Mine"; it.isLocked = true; });
        f.edit("Prototype", [](GanttItem &it) { it.workDays = 6; }); // to the 19th, and the file to the 20th
        f.edit([](ChartModel &m) {
            GanttItem mine = GanttItem::make(ItemKind::Task, QDate(2026, 1, 8), int(m.items.size()));
            mine.name = "My own";
            mine.duration = 2;
            mine.notes = "Not from the file";
            m.items.push_back(mine);
        });
        const GanttItem mine = f.named("My own");
        const auto count = f.chart().items.size();
        const auto result = f.update(workbook("plan-changed"), Format::Xlsx);
        QCOMPARE(setOf(result.updated), f.ids({"User research", "Prototype", "Implement", "Launch"}));
        QCOMPARE(setOf(result.added), f.ids({"Train support"}));
        QCOMPARE(setOf(result.missing), f.ids({"Write help"}));
        QVERIFY(!result.looksDifferent);
        // What lengthening it carried along gives way too, and is said with it.
        QSet<QString> said;
        for (const auto &o : result.overrides)
            said.insert(f.chart().find(o.item)->name + QLatin1Char(' ') + o.field);
        QCOMPARE(said, (QSet<QString>{"Prototype finish", "Implement start", "Implement finish", "Launch start", "Launch finish"}));
        const FileImport::Override own{f.named("Prototype").id, "finish", "2026-01-19", "2026-01-20"};
        QCOMPARE(result.overrides.count(own), 1);
        QCOMPARE(FileImport::text(own, f.chart()), QStringLiteral("Prototype: finish 19 Jan 2026 → 20 Jan 2026"));

        QCOMPARE(f.named("User research").notes, QStringLiteral("Mine"));
        QVERIFY(f.named("User research").isLocked);
        QCOMPARE(f.span("Prototype"), span("2026-01-12", "2026-01-20"));
        QCOMPARE(f.named("Prototype").percentComplete, 1.0);
        QCOMPARE(f.span("Implement"), span("2026-01-21", "2026-02-06"));
        QCOMPARE(f.values("Implement")["resources"].toArray(), QJsonArray{"Bob"});
        QCOMPARE(f.named("Launch").kind, ItemKind::Milestone);
        QCOMPARE(f.span("Launch"), span("2026-02-09", "2026-02-09"));
        QCOMPARE(f.values("Launch")["predecessors"].toArray(), (QJsonArray{"5FS", "8FS"}));
        QCOMPARE(f.named("Train support").parent, f.named("Build").id);
        QCOMPARE(f.named("Train support").row, f.named("Implement").row + 1); // beneath the row above it
        QVERIFY(f.named("Write help").external->notFound);
        QCOMPARE(f.named("Write help").parent, f.named("Build").id);
        const GanttItem kept = f.named("My own");
        QCOMPARE(kept.id, mine.id);
        QCOMPARE(kept.notes, mine.notes);
        QCOMPARE(kept.start, mine.start);
        QVERIFY(!kept.external);
        QCOMPARE(f.chart().items.size(), count + 1);
        QSet<int> rows;
        for (const GanttItem &it : f.chart().items)
            rows.insert(it.row);
        QCOMPARE(rows.size(), f.chart().items.size()); // nothing covered

        // It's all agreed now, and the row that went can come back.
        const ChartProject before = f.project;
        QCOMPARE(f.update(workbook("plan-changed"), Format::Xlsx).missing, result.missing);
        QVERIFY(f.project == before);
        QCOMPARE(f.update(workbook("plan"), Format::Xlsx).missing, QVector<QUuid>{f.named("Train support").id});
        QVERIFY(!f.named("Write help").external->notFound);
    }

    // ---- The settling table --------------------------------------------------------------

    // Every field, with what the file says next and what the person made it instead.
    void eachFieldSettlesOnItsOwn_data()
    {
        using Edit = std::function<void(GanttItem &)>;
        QTest::addColumn<int>("column");
        QTest::addColumn<QByteArray>("cell");
        QTest::addColumn<QJsonValue>("file");
        QTest::addColumn<Edit>("edit");
        auto add = [](const char *field, int column, const char *cell, const QJsonValue &file, const Edit &edit) {
            QTest::newRow(field) << column << QByteArray(cell) << file << edit;
        };
        add("name", 1, "Design work", "Design work", [](GanttItem &it) { it.name = "My design"; });
        add("start", 4, "2026-01-06", "2026-01-06", [](GanttItem &it) { it.start = it.start.addDays(2); it.duration -= 2; it.workDays = it.duration; });
        add("finish", 5, "2026-01-12", "2026-01-12", [](GanttItem &it) { it.workDays = 3; it.duration = 3; });
        add("complete", 7, "60", 60.0, [](GanttItem &it) { it.percentComplete = 0.25; });
        add("notes", 10, "Second", "Second", [](GanttItem &it) { it.notes = "Mine"; });
        add("deadline", 13, "2026-01-22", "2026-01-22", [](GanttItem &it) { it.deadline.reset(); });
        add("baselineFinish", 12, "2026-01-09", "2026-01-09", [](GanttItem &it) { it.baselineFinish = it.baselineFinish->addDays(3); });
        add("resources", 8, "Alice; Carol", QJsonArray{"Alice", "Carol"}, [](GanttItem &it) { it.resourceIDs.clear(); });
        add("marker:Risk", 15, "High", "High", [](GanttItem &it) { it.markers.clear(); });
        add("note:Risk", 16, "Because", "Because", [](GanttItem &it) { it.markers[0].note = "Mine"; });
        add("repeats", 17, "every 2 weeks for 1 time", "every 2 weeks for 1 time", [](GanttItem &it) { it.recurrence.reset(); });
        add("marker:Late", 14, "Yes", true, [](GanttItem &) {});
        add("work", 6, "16", 16.0, [](GanttItem &) {});
    }
    void eachFieldSettlesOnItsOwn()
    {
        QFETCH(int, column);
        QFETCH(QByteArray, cell);
        QFETCH(QJsonValue, file);
        QFETCH(std::function<void(GanttItem &)>, edit);
        const QString field = QString::fromLatin1(QTest::currentDataTag());
        QList<QByteArray> cells = kDesign.split(',');
        cells[column] = cell;
        const QByteArray changed = replaced(kTable, kDesign, cells.join(','));
        auto value = [&](Fixture &f) -> QJsonValue { return f.values(f.row("2")).value(field); };

        // The file's news is taken.
        Fixture f;
        const QJsonValue original = value(f);
        auto result = f.update(changed);
        QCOMPARE(value(f), file);
        QCOMPARE(result.updated, QVector<QUuid>{f.row("2").id});
        QVERIFY(result.overrides.isEmpty());
        QCOMPARE(f.update(changed), FileImport::Result());

        // The person's change is kept while the file says nothing new.
        f = Fixture();
        f.edit("Design", edit);
        const QJsonValue mine = value(f);
        if (mine == original)
            return; // one with nothing to edit back
        result = f.update(kTable);
        QCOMPARE(value(f), mine);
        QCOMPARE(result, FileImport::Result());
        // Both changed: the file's, and it's said.
        result = f.update(changed);
        QCOMPARE(FileImport::forecast(result),
                 QStringLiteral("Of its tasks, 1 would change. 1 change of yours would be replaced by the file’s."));
        QCOMPARE(value(f), file);
        QCOMPARE(result.overrides.size(), 1);
        QCOMPARE(result.overrides[0].field, field);
        QCOMPARE(result.overrides[0].chart, mine.isUndefined() ? QJsonValue(QJsonValue::Null) : mine);
    }

    void linksSettleToo()
    {
        Fixture f;
        GanttItem mine = GanttItem::make(ItemKind::Task, QDate(2026, 1, 5), 9);
        mine.duration = 1;
        mine.name = "Mine";
        f.edit([&](ChartModel &m) {
            m.items.push_back(mine);
            m.dependencies.push_back(Dependency{QUuid::createUuid(), mine.id, f.named("Build").id, DependencyType::FinishToStart});
        });
        f.update(replaced(replaced(kTable, "Bob,2FS", "Bob,2SS"), ",3FS,", ",,"));
        QCOMPARE(f.values("Build")["predecessors"].toArray(), QJsonArray{"2SS"});
        QVERIFY(!f.values("Ship").contains("predecessors"));
        QCOMPARE(std::count_if(f.chart().dependencies.cbegin(), f.chart().dependencies.cend(), [&](const Dependency &d) { return d.from == mine.id; }), 1); // the person's own
        // One taken off the chart isn't put back by a file that still has it.
        f = Fixture();
        f.edit([](ChartModel &m) { m.dependencies.clear(); });
        QCOMPARE(f.update(kTable), FileImport::Result());
        QVERIFY(f.chart().dependencies.isEmpty());
    }

    // ---- Shape ---------------------------------------------------------------------------

    void rowsMoveBetweenPhasesAndChangeKind()
    {
        Fixture f;
        // Build comes out of the phase, Ship holds a new row, and becomes a phase.
        const QByteArray changed = kHeader + "1,Phase,Summary,1,2026-01-05,2026-01-09,,,,,,,,,,,\n" + kDesign
            + "\n3,Build,Milestone,1,2026-01-12,2026-01-12,,0,Bob,2FS,,,,,,,\n"
              "4,Ship,Summary,1,2026-01-19,2026-01-20,,0,,,,,,,,,\n"
              "5,Pack,Task,2,2026-01-19,2026-01-20,,0,Dee,3FS,,,,,,,";
        f.update(changed);
        QVERIFY(f.named("Build").parent.isNull());
        QCOMPARE(f.named("Build").kind, ItemKind::Milestone);
        QCOMPARE(f.named("Build").duration, 0);
        QCOMPARE(f.named("Ship").kind, ItemKind::Summary);
        QCOMPARE(f.named("Pack").parent, f.named("Ship").id);
        QCOMPARE(f.span("Phase"), span("2026-01-05", "2026-01-09"));
        QCOMPARE(f.span("Ship"), span("2026-01-19", "2026-01-20"));
        QCOMPARE(f.update(changed), FileImport::Result());
        // And back: Ship has dates of its own again once it holds nothing.
        f.edit([](ChartModel &m) { m.items.removeIf([](const GanttItem &it) { return it.name == QLatin1String("Pack"); }); });
        f.update(kTable);
        QCOMPARE(f.named("Ship").kind, ItemKind::Milestone);
        QCOMPARE(f.span("Ship"), span("2026-01-19", "2026-01-19"));
        QCOMPARE(f.named("Build").parent, f.named("Phase").id);
        QCOMPARE(f.span("Build"), span("2026-01-12", "2026-01-16"));
        QVERIFY(f.update(kTable).updated.isEmpty());
    }

    // A start before the chart's first day moves the first day.
    void earlierWorkExtendsTheChart()
    {
        Fixture f;
        f.update(replaced(kTable, "2,2026-01-05,2026-01-09", "2,2025-12-29,2026-01-09"));
        QCOMPARE(f.span("Design"), span("2025-12-29", "2026-01-09"));
        QCOMPARE(f.span("Build"), span("2026-01-12", "2026-01-16"));
        QVERIFY(f.chart().projectStart <= QDate(2025, 12, 29));
    }

    // ---- What isn't news -----------------------------------------------------------------

    void aColumnThatIsntThereIsntCompared()
    {
        const QByteArray plain = "ID,Name,Start,Finish\n1,Design,2026-01-05,2026-01-09";
        Fixture f(plain);
        f.edit("Design", [](GanttItem &it) { it.notes = "Mine"; it.percentComplete = 0.4; });
        QCOMPARE(f.update(plain), FileImport::Result());
        // One that turns up later is compared with empty.
        const auto result = f.update("ID,Name,Start,Finish,Resources,Notes\n1,Design,2026-01-05,2026-01-09,Bob,Theirs");
        QCOMPARE(result.overrides.size(), 1);
        QCOMPARE(result.overrides[0].field, QStringLiteral("notes"));
        QCOMPARE(f.named("Design").notes, QStringLiteral("Theirs"));
        // And one taken out of the file empties nothing.
        QCOMPARE(f.update(plain), FileImport::Result());
        QCOMPARE(f.named("Design").notes, QStringLiteral("Theirs"));
        QCOMPARE(f.chart().resources.size(), 1);
        QCOMPARE(f.chart().resources[0].name, QStringLiteral("Bob"));
    }

    // Bob works Mondays to Fridays, so a Sunday start is drawn on the Monday: the chart's doing,
    // not a change anybody made.
    void whatTheChartMadeOfADateIsntAChange()
    {
        const QByteArray sunday = "ID,Name,Start,Finish,Resources\n1,Design,2026-01-11,2026-01-16,Bob";
        Fixture f(sunday);
        QCOMPARE(f.span("Design").first(), QStringLiteral("2026-01-12"));
        QCOMPARE(f.update(sunday), FileImport::Result());
        const auto result = f.update("ID,Name,Start,Finish,Resources\n1,Design,2026-01-13,2026-01-16,Bob");
        QVERIFY(result.overrides.isEmpty());
        QCOMPARE(f.span("Design"), span("2026-01-13", "2026-01-16"));
    }

    // On the port an import that breaks its own links is moved to keep them as it lands (see
    // "Divergences to resolve" in linux_qt/README.md). That's the chart's doing too.
    void whatALinkMadeOfADateIsntAChange()
    {
        const QByteArray broken = "ID,Name,Start,Finish,Predecessors\n1,One,2026-01-05,2026-01-09,\n2,Two,2026-01-07,2026-01-08,1";
        Fixture f(broken);
        QCOMPARE(f.span("Two").first(), QStringLiteral("2026-01-10"));
        QCOMPARE(f.update(broken), FileImport::Result());
        const auto result = f.update("ID,Name,Start,Finish,Predecessors\n1,One,2026-01-05,2026-01-09,\n2,Two,2026-01-12,2026-01-13,1");
        QVERIFY(result.overrides.isEmpty());
        QCOMPARE(f.span("Two"), span("2026-01-12", "2026-01-13"));
    }

    // The start moved here and the finish there, past each other: the bar is a day long.
    void aFinishBeforeTheStartMakesADaysTask()
    {
        Fixture f;
        f.edit("Build", [](GanttItem &it) { it.start = it.start.addDays(3); it.workDays = 2; }); // the 15th and 16th
        const QByteArray changed = replaced(kTable, "2026-01-12,2026-01-16", "2026-01-12,2026-01-13");
        f.update(changed);
        QCOMPARE(f.span("Build"), span("2026-01-13", "2026-01-13"));
        QCOMPARE(f.update(changed), FileImport::Result());
    }

    void theBaselinesEndsSettleApart()
    {
        Fixture f;
        f.edit("Design", [](GanttItem &it) { it.baselineStart = it.baselineStart->addDays(1); });
        const QByteArray changed = replaced(kTable, "2026-01-05,2026-01-08,", "2026-01-05,2026-01-09,");
        QVERIFY(f.update(changed).overrides.isEmpty());
        QCOMPARE(f.values("Design")["baselineStart"].toString(), QStringLiteral("2026-01-06"));
        QCOMPARE(f.values("Design")["baselineFinish"].toString(), QStringLiteral("2026-01-09"));
        // One cleared here comes back whole.
        f = Fixture();
        f.edit("Design", [](GanttItem &it) { it.baselineStart.reset(); it.baselineFinish.reset(); });
        f.update(changed);
        QVERIFY(f.named("Design").baselineStart && f.named("Design").baselineFinish);
        QCOMPARE(f.update(changed), FileImport::Result());
    }

    void whatWasDeletedStaysDeleted()
    {
        Fixture f;
        f.edit([&](ChartModel &m) { Ops::deleteItems(m, {f.named("Ship").id}); });
        QCOMPARE(f.project.connections[0].options["dismissed"].toArray(), QJsonArray{"row/4"});
        QCOMPARE(f.update(kTable), FileImport::Result());
        External::forgetDismissed(f.project.connections[0]);
        QCOMPARE(f.update(kTable).added.size(), 1);
        QCOMPARE(f.named("Ship").kind, ItemKind::Milestone);
    }

    void aRowOnAnotherTabIsntAddedAgain()
    {
        Fixture f;
        const QUuid first = f.project.activeSheetID;
        const GanttItem ship = f.named("Ship");
        f.project.addSheet();
        f.chart().items = {ship};
        Ops::deleteItems(f.project.sheets[f.project.indexOf(first)].chart, {ship.id});
        f.project.activeSheetID = first;
        QVERIFY(f.update(kTable).added.isEmpty());
    }

    void rowsLeftOutForHavingNoDatesArentGone()
    {
        Fixture f;
        QVERIFY(f.update(replaced(kTable, "2026-01-19,2026-01-19", ",")).missing.isEmpty());
        QCOMPARE(f.span("Ship"), span("2026-01-19", "2026-01-19"));
    }

    // ---- Update or replace ---------------------------------------------------------------

    void anotherPlanWithTheSameIDsIsDoubted()
    {
        Fixture f;
        // Renaming on the chart isn't the file's doing.
        for (const QString &name : {QStringLiteral("Design"), QStringLiteral("Build"), QStringLiteral("Ship")})
            f.edit(name, [&](GanttItem &it) { it.name = QStringLiteral("Something else entirely %1%2").arg(name.size()).arg(name); });
        QVERIFY(!f.update(kTable).looksDifferent);
        QVERIFY(f.update("ID,Name,Start\n1,Hire,2026-01-05\n2,Train,2026-01-05\n3,Build office,2026-01-05\n4,Open,2026-01-05").looksDifferent);
        QVERIFY(FileImport::areSimilar("Research", "User research") && FileImport::areSimilar("Phase 1: Design", "design (phase 1)"));
        QVERIFY(!FileImport::areSimilar("Design", "Build") && !FileImport::areSimilar("", "Build"));
    }

    void rowsWithoutIDsAreOnlyReplaced()
    {
        Fixture f;
        const ImportedPlan p = planOf("Name,Start\nAlpha,2026-01-05");
        QVERIFY(p.keys.isEmpty());
        QVERIFY(FileImport::replace(f.project, f.project.activeSheetID, p, "Other.csv").isNull());
        QCOMPARE(f.chart().items.size(), 1);
        QCOMPARE(f.chart().items[0].name, QStringLiteral("Alpha"));
        QVERIFY(!f.chart().items[0].external && f.project.connections.isEmpty());
    }

    void replacingMakesANewConnection()
    {
        Fixture f;
        const QUuid was = f.connection;
        const ChartProject before = f.project;
        f.connection = FileImport::replace(f.project, f.project.activeSheetID, planOf(kTable), "Plan.csv");
        External::settleDismissed(f.project, before);
        QCOMPARE(f.project.connections.size(), 1);
        QCOMPARE(f.project.connections[0].id, f.connection);
        QVERIFY(f.connection != was);
        QCOMPARE(External::dismissedCount(f.project.connections[0]), 0);
    }

    // MSPDI's rows have UIDs, so a plan exported and brought back is recognised.
    void projectFilesUpdateToo()
    {
        ChartModel m = planOf(kTable).chart;
        for (GanttItem &it : m.items)
            it.recurrence.reset(); // MSPDI numbers a series, so its names wouldn't be the file's
        const QByteArray xml = encode(m, Format::Mspdi);
        Fixture f(xml, Format::Mspdi);
        QCOMPARE(f.update(xml, Format::Mspdi), FileImport::Result());
        for (GanttItem &it : m.items)
            if (it.name == QLatin1String("Design"))
                it.name = "Design work";
        QCOMPARE(f.update(encode(m, Format::Mspdi), Format::Mspdi).updated.size(), 1);
        f.named("Design work");
    }

    void aLongPlanIsQuick()
    {
        auto table = [](const char *finish) {
            QByteArray out = "ID,Name,Start,Finish,Predecessors";
            for (int i = 1; i <= 1000; ++i) {
                const QByteArray n = QByteArray::number(i);
                out += "\n" + n + ",Task " + n + ",2026-01-05," + finish + "," + (i > 1 ? QByteArray::number(i - 1) + "SS" : QByteArray());
            }
            return out;
        };
        Fixture f(table("2026-01-09"));
        QElapsedTimer t;
        t.start();
        QCOMPARE(f.update(table("2026-01-12")).updated.size(), 1000);
        // As the Mac's allows. GitHub's Windows machine took 5.2 seconds with other tests beside it.
        QVERIFY2(t.elapsed() < 20000, qPrintable(QString::number(t.elapsed())));
        qInfo("%lld ms", t.elapsed());
    }

    // ---- In the window -------------------------------------------------------------------

    void theWindowImportsThenUpdates()
    {
        const QString path = copyAs("plan", "R&D plan.xlsx");
        Window t;
        QVERIFY(t.importer && t.updateAction());
        QVERIFY(!t.updateAction()->isEnabled());
        QCOMPARE(t.updateAction()->text(), QStringLiteral("&Update from File"));

        // An empty chart is replaced without asking.
        t.import(path);
        QCOMPARE(t.asked, QString());
        QCOMPARE(t.doc()->undoStack()->count(), 1);
        QCOMPARE(t.doc()->undoStack()->undoText(), QStringLiteral("Import"));
        QCOMPARE(t.importer->text(), QStringLiteral("R&amp;D plan.xlsx: imported.\n1 row was left out for having no dates: “Total”"));
        QVERIFY(t.updateAction()->isEnabled());
        QCOMPARE(t.updateAction()->text(), QStringLiteral("&Update from “R&&D plan.xlsx”"));
        // Where it is stays on this machine.
        QVERIFY(!FileFormat::encode(t.doc()->project()).contains(m_dir.path().toUtf8()));

        // The same file again: nothing to undo, and it says so.
        t.update();
        QCOMPARE(t.asked, QString());
        QCOMPARE(t.doc()->undoStack()->count(), 1);
        QVERIFY(t.importer->text().startsWith("R&amp;D plan.xlsx: nothing has changed."));

        // The file changes, and so has the chart.
        const QUuid prototype = t.named("Prototype")->id;
        t.doc()->apply("Lengthen", [&](ChartModel &m) { m.find(prototype)->workDays = 6; });
        QCOMPARE(copyAs("plan-changed", "R&D plan.xlsx"), path);
        QTest::qWait(1100); // when it was updated is kept to the second
        t.update();
        QCOMPARE(t.asked, QString()); // it's plainly the same plan
        QCOMPARE(t.doc()->undoStack()->count(), 3);
        QCOMPARE(t.doc()->undoStack()->undoText(), QStringLiteral("Update from Import"));
        const QString said = t.importer->text();
        for (const char *part : {">4 updated<", ">1 added<", ">5 changes of yours replaced<", ">1 not in the file<", "Prototype: finish 19 Jan 2026 → 20 Jan 2026", "and 1 more"})
            QVERIFY2(said.contains(QString::fromUtf8(part)), part);
        QVERIFY(!t.importer->findChild<QLabel *>("importOverrides")->toolTip().isEmpty());
        // Each count selects its tasks.
        emit t.importer->findChildren<QLabel *>().first()->linkActivated("added");
        QCOMPARE(t.doc()->selection().items, QList<QUuid>{t.named("Train support")->id});

        // Undone, the strip goes, and the person's own work is back.
        t.doc()->undoStack()->undo();
        QCOMPARE(t.importer->text(), QString());
        QVERIFY(!t.named("Train support") && t.named("Prototype")->workDays == 6);
        t.doc()->undoStack()->undo();
        t.doc()->undoStack()->undo();
        QVERIFY(t.doc()->model().items.isEmpty() && !t.updateAction()->isEnabled());
    }

    void theWindowAsksUpdateOrReplace()
    {
        const QString plan = copyAs("plan", "Plan.xlsx"), changed = copyAs("plan-changed", "Changed.xlsx");
        Window t;
        t.import(plan);
        t.import(changed);
        QVERIFY(t.asked.startsWith(QStringLiteral("Update this chart from “Changed.xlsx”, or replace it?")));
        QVERIFY(t.asked.contains(QStringLiteral("Of its tasks, 4 would change, 1 would be added, and 1 isn’t in the file any more.")));
        QCOMPARE(QSet<QString>(t.buttons.begin(), t.buttons.end()), (QSet<QString>{"Update Chart", "Replace Chart", "Cancel"}));
        QCOMPARE(t.preselected.remove('&'), QStringLiteral("Update Chart"));
        QCOMPARE(t.doc()->undoStack()->count(), 1); // cancelled

        const QUuid launch = t.named("Launch")->id;
        t.import(changed, "Update Chart");
        QCOMPARE(t.doc()->undoStack()->count(), 2);
        QCOMPARE(t.named("Launch")->id, launch);
        QCOMPARE(t.updateAction()->text(), QStringLiteral("&Update from “Changed.xlsx”"));
        t.import(plan, "Replace Chart");
        QCOMPARE(t.doc()->undoStack()->count(), 3);
        QVERIFY(t.named("Launch")->id != launch);
        QCOMPARE(t.doc()->project().connections.size(), 1);

        // Another plan with the same IDs is doubted, from the menu too.
        QFile other(m_dir.filePath("Other.csv"));
        QVERIFY(other.open(QIODevice::WriteOnly));
        other.write("ID,Name,Start\n1,Hire,2026-01-05\n2,Train,2026-01-05\n3,Lease office,2026-01-05\n");
        other.close();
        t.import(other.fileName(), "Update Anyway");
        QVERIFY(t.asked.contains("it may be a different plan"));
        QCOMPARE(t.preselected.remove('&'), QStringLiteral("Replace Chart"));
        QVERIFY(t.named("Hire"));

        // One whose rows can't be told apart can only replace, and says why.
        QFile bare(m_dir.filePath("Bare.csv"));
        QVERIFY(bare.open(QIODevice::WriteOnly));
        bare.write("Name,Start\nAlpha,2026-01-05\n");
        bare.close();
        t.import(bare.fileName(), "Replace Chart");
        QVERIFY(t.asked.contains("The chart can't be updated from this file. It has no ID column. Every row needs an ID of its own."));
        QVERIFY(!t.buttons.contains("Update Chart"));
        QVERIFY(t.importer->text().contains("To update this chart from the file later, every row needs an ID of its own. It has no ID column."));
        QVERIFY(!t.updateAction()->isEnabled() && t.doc()->project().connections.isEmpty());
    }

    void aFileThatHasMovedIsAskedFor()
    {
        const QString path = copyAs("plan", "Moving.xlsx");
        Window t;
        t.import(path);
        QVERIFY(QFile::remove(path));
        const QString elsewhere = copyAs("plan-changed", "Moved.xlsx");
        QString title;
        t.importer->chooseFile = [&](const QString &each) { title = each; return elsewhere; };
        t.update("Update Chart");
        QCOMPARE(title, QStringLiteral("Where is “Moving.xlsx”? Choose it to update this chart from it."));
        QVERIFY(t.named("Train support"));
        // Known from then on.
        title.clear();
        t.update();
        QCOMPARE(title, QString());
        QVERIFY(t.importer->text().startsWith("Moved.xlsx: ")); // one task still isn't in it
        // What can't be read says why, and changes nothing.
        const int count = t.doc()->undoStack()->count();
        t.import(copyAs("formula-without-an-answer", "Bad.xlsx"));
        QVERIFY(t.asked.contains("The formula in cell E4 has no answer"));
        QCOMPARE(t.doc()->undoStack()->count(), count);
    }

    void onlyTheLastFiftyFilesAreRemembered()
    {
        // On Windows an absolute path has a drive.
        const auto absolute = [](const char *path) { return QFileInfo(QString::fromLatin1(path)).absoluteFilePath(); };
        QVector<QUuid> ids;
        for (int i = 0; i < ImportedFiles::kLimit + 1; ++i) {
            ids << QUuid::createUuid();
            ImportedFiles::note(QStringLiteral("/plans/%1.csv").arg(i), ids.last());
        }
        QCOMPARE(ImportedFiles::path(ids[0]), QString());
        QCOMPARE(ImportedFiles::path(ids[1]), absolute("/plans/1.csv"));
        ImportedFiles::note("/moved.csv", ids[1]); // again: the newest now, and no more of them
        QCOMPARE(ImportedFiles::path(ids[1]), absolute("/moved.csv"));
        QCOMPARE(ImportedFiles::path(ids[2]), absolute("/plans/2.csv"));
    }

    void theInspectorShowsTheImportedFile()
    {
        const QString path = copyAs("plan", "Plan.xlsx");
        Window t;
        t.w.resize(1300, 900);
        t.w.show();
        t.import(path);
        t.doc()->setSelection(Selection::ofBackground());
        QCoreApplication::processEvents();
        auto label = [&](const char *n) { return t.w.findChild<QLabel *>(QLatin1String(n)); };
        auto button = [&](const char *n) { return t.w.findChild<QPushButton *>(QLatin1String(n)); };
        QVERIFY(label("importedName"));
        QCOMPARE(label("importedName")->text(), QStringLiteral("Plan.xlsx (Plan)"));
        QVERIFY(button("importedBringBack")->isHidden());

        const QUuid launch = t.named("Launch")->id;
        t.doc()->apply("Delete", [&](ChartModel &m) { Ops::deleteItems(m, {launch}); });
        QCoreApplication::processEvents();
        QVERIFY(!button("importedBringBack")->isHidden());
        QCOMPARE(label("importedNote")->text(), QStringLiteral("1 task removed from the chart is left out when updating."));
        t.update();
        QVERIFY(!t.named("Launch"));
        button("importedBringBack")->click();
        QCOMPARE(t.doc()->undoStack()->undoText(), QStringLiteral("Bring Back Imported Tasks"));
        t.update();
        QVERIFY(t.named("Launch"));

        button("importedRemove")->click();
        QCoreApplication::processEvents();
        QCOMPARE(t.doc()->undoStack()->undoText(), QStringLiteral("Disconnect from File"));
        QVERIFY(!t.updateAction()->isEnabled() && t.doc()->project().connections.isEmpty());
        QVERIFY(t.named("Launch") && !t.named("Launch")->external);
        QCOMPARE(t.importer->text(), QString());
        if (const QString shots = qEnvironmentVariable("GANTLETT_SHOTS"); !shots.isEmpty())
            QVERIFY(t.w.grab().save(shots + "/imported.png"));
    }
};

QTEST_MAIN(TestImport)
#include "tst_import.moc"
