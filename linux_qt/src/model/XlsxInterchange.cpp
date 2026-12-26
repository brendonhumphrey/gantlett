// Reading a plan from an Excel workbook, the macOS app's XLSXInterchange: a sheet becomes the
// rows a CSV file would hold, and Csv::read takes it from there.
#include "Interchange.h"
#include "ZipReader.h"

#include <QHash>
#include <QRegularExpression>
#include <QXmlStreamReader>
#include <algorithm>
#include <cmath>
#include <functional>

namespace Interchange::Xlsx {

namespace {

const QString kUnreadable =
    QStringLiteral("That file couldn’t be read as an Excel workbook. If it opens in Excel, save it there as an Excel Workbook "
                   "(.xlsx), then import it again.");
const QString kTooLarge =
    QStringLiteral("That workbook is too large to import. Copy the sheet with the plan into a workbook of its own, with no more "
                   "than 10,000 rows.");
static_assert(kRowLimit == 10'000);

using Csv::Field;

struct Cell {
    enum class Kind {
        Text,
        Number,
        Flag,
        Error,
        Unanswered, // a formula whose result was never saved
    };
    Kind kind = Kind::Text;
    QString text = {};
    double number = 0; // a flag's is 1 when it's on
    NumberStyle style = NumberStyle::Plain;
};

QString shortest(double v) { return QString::number(v, 'g', QLocale::FloatingPointShortest); }

// A cell as the task table's reader expects it under `field`.
QString textOf(const Cell &c, std::optional<Field> field, bool is1904)
{
    switch (c.kind) {
    case Cell::Kind::Text: return c.text;
    case Cell::Kind::Error:
    case Cell::Kind::Unanswered: return {};
    case Cell::Kind::Flag:
        return field == Field::PercentComplete ? (c.number != 0 ? QStringLiteral("100%") : QStringLiteral("0%"))
                                               : (c.number != 0 ? QStringLiteral("Yes") : QStringLiteral("No"));
    case Cell::Kind::Number: break;
    }
    const QString plain = c.number == std::round(c.number) && std::abs(c.number) < 1e15 ? QString::number(qint64(c.number)) : shortest(c.number);
    // The year in four figures, which Qt::ISODate gives.
    auto date = [&] { return day(c.number, is1904).toString(Qt::ISODate); };
    if (!field)
        return c.style == NumberStyle::Date && !date().isEmpty() ? date() : plain;
    switch (*field) {
    // A number in a date's column is a date however it's shown.
    case Field::Start:
    case Field::Finish:
    case Field::BaselineStart:
    case Field::BaselineFinish:
    case Field::Deadline: return date();
    case Field::Work: return c.style == NumberStyle::Time ? shortest(c.number * 24) : plain;
    case Field::PercentComplete: return c.style == NumberStyle::Percent ? shortest(c.number * 100) + QLatin1Char('%') : plain;
    case Field::Id:
    case Field::UniqueId:
    case Field::Duration:
    case Field::OutlineLevel:
    case Field::Predecessors: return plain;
    default: return c.style == NumberStyle::Date && !date().isEmpty() ? date() : plain;
    }
}

struct Place {
    int column = 0, row = 0;
};

// "BC12" as its column and row, from 0.
std::optional<Place> placeOf(QStringView reference)
{
    qsizetype letters = 0;
    int column = 0;
    for (; letters < reference.size(); ++letters) {
        const char16_t c = reference[letters].toUpper().unicode();
        if (c < u'A' || c > u'Z')
            break;
        if (letters == 3)
            return std::nullopt;
        column = column * 26 + c - u'A' + 1;
    }
    bool ok = false;
    const int row = reference.mid(letters).toInt(&ok);
    if (letters == 0 || !ok || row <= 0)
        return std::nullopt;
    return Place{column - 1, row - 1};
}

QString lettersOf(int column)
{
    QString out;
    for (int rest = column + 1; rest > 0; rest = (rest - 1) / 26)
        out.prepend(QChar(u'A' + (rest - 1) % 26));
    return out;
}

// Text as Office writes it, with control characters as _x000D_.
QString unescaped(const QString &text)
{
    if (!text.contains(QLatin1String("_x")))
        return text;
    static const QRegularExpression coded(QStringLiteral("_x([0-9A-Fa-f]{4})_"));
    QString out;
    qsizetype from = 0;
    for (auto it = coded.globalMatch(text); it.hasNext();) {
        const auto m = it.next();
        out += QStringView(text).mid(from, m.capturedStart() - from);
        if (const QChar c(m.capturedView(1).toUShort(nullptr, 16)); !c.isSurrogate())
            out += c;
        from = m.capturedEnd();
    }
    out += QStringView(text).mid(from);
    return out.replace(QLatin1String("\r\n"), QLatin1String("\n")).replace(QLatin1Char('\r'), QLatin1Char('\n'));
}

using Attributes = QXmlStreamAttributes;

QString attribute(const Attributes &all, QLatin1StringView name) { return all.value(name).toString(); }
std::optional<int> intAttribute(const Attributes &all, QLatin1StringView name)
{
    bool ok = false;
    const int n = all.value(name).toInt(&ok);
    return ok ? std::optional(n) : std::nullopt;
}

// Reads one part, telling of each element as it opens, and as it closes with the text directly in
// it. A document type declaration ends it: a workbook has none, and entities that expand to
// gigabytes, or name a file, need one.
struct Parser {
    std::function<void(QStringView element, const Attributes &)> onStart = {};
    std::function<void(QStringView element, const Attributes &, const QString &text)> onEnd = {};
    std::function<bool()> shouldStop = {};

    bool read(const QByteArray &data) const
    {
        QXmlStreamReader xml(data);
        struct Open {
            Attributes attributes;
            QString text;
        };
        QVector<Open> open;
        while (!xml.atEnd()) {
            switch (xml.readNext()) {
            case QXmlStreamReader::DTD: return false;
            case QXmlStreamReader::StartElement:
                open.push_back({xml.attributes(), {}});
                if (onStart)
                    onStart(xml.name(), open.last().attributes);
                break;
            case QXmlStreamReader::Characters:
                if (!open.isEmpty())
                    open.last().text += xml.text();
                break;
            case QXmlStreamReader::EndElement: {
                const Open closed = open.takeLast();
                if (onEnd)
                    onEnd(xml.name(), closed.attributes, closed.text);
                if (shouldStop && shouldStop())
                    return true;
                break;
            }
            default: break;
            }
        }
        return !xml.hasError();
    }
};

// ---------------------------------------------------------------------------------------
// A sheet

class SheetReader
{
public:
    SheetReader(const QStringList &strings, const QVector<NumberStyle> &styles, bool is1904)
        : m_strings(strings), m_styles(styles), m_is1904(is1904)
    {
    }

    const std::optional<Csv::Header> &header() const { return m_header; }
    bool isTooLong() const { return m_isTooLong; }

    bool read(const QByteArray &data)
    {
        Parser p;
        p.onStart = [this](QStringView e, const Attributes &a) {
            if (e == QLatin1String("row")) {
                const auto number = intAttribute(a, QLatin1StringView("r"));
                m_row = number ? *number - 1 : m_row + 1;
                m_level = std::clamp(intAttribute(a, QLatin1StringView("outlineLevel")).value_or(0), 0, 7);
                m_column = -1;
                m_cells.clear();
            } else if (e == QLatin1String("c")) {
                const auto place = placeOf(a.value(QLatin1String("r")));
                m_column = place ? place->column : m_column + 1;
                m_value.reset();
                m_inline.clear();
                m_hasFormula = false;
            } else if (e == QLatin1String("rPh")) {
                m_isPhonetic = true;
            }
        };
        p.onEnd = [this](QStringView e, const Attributes &a, const QString &text) {
            if (e == QLatin1String("v")) {
                m_value = text;
            } else if (e == QLatin1String("f")) {
                m_hasFormula = true;
            } else if (e == QLatin1String("t")) {
                if (!m_isPhonetic)
                    m_inline += text;
            } else if (e == QLatin1String("rPh")) {
                m_isPhonetic = false;
            } else if (e == QLatin1String("c")) {
                if (m_column < kColumnLimit)
                    if (const auto c = cell(a))
                        m_cells.insert(m_column, *c);
            } else if (e == QLatin1String("row")) {
                endRow();
            } else if (e == QLatin1String("mergeCell")) {
                const QStringList ends = attribute(a, QLatin1StringView("ref")).split(QLatin1Char(':'));
                if (ends.size() != 2)
                    return;
                const auto from = placeOf(ends[0]), to = placeOf(ends[1]);
                if (from && to && from->row < to->row && from->column < kColumnLimit)
                    m_merges.push_back({from->column, from->row, to->row});
            }
        };
        p.shouldStop = [this] { return m_isTooLong || (!m_header && m_rows.size() >= kHeaderDepth); };
        return p.read(data);
    }

    Project project(QString &error)
    {
        const Csv::Header &head = *m_header;
        fillMerged(head);
        for (const Row &row : std::as_const(m_rows))
            for (auto it = row.cells.cbegin(); it != row.cells.cend(); ++it)
                if (it->kind == Cell::Kind::Unanswered && head.fieldAt(it.key())) {
                    error = QStringLiteral("The formula in cell %1%2 has no answer saved with it. Open the workbook in Excel, save "
                                           "it, then import it again.")
                                .arg(lettersOf(it.key()))
                                .arg(row.number + 1);
                    return {};
                }
        QVector<QStringList> table;
        QVector<int> levels;
        for (const Row &row : std::as_const(m_rows)) {
            table.push_back(texts(row.cells));
            levels.push_back(row.level);
        }
        return Csv::read(table, head, levels);
    }

private:
    using Cells = QMap<int, Cell>; // by column
    struct Row {
        int number;
        int level;
        Cells cells;
    };
    struct Merge {
        int column, first, last;
    };

    std::optional<Cell> cell(const Attributes &a) const
    {
        const QStringView type = a.value(QLatin1String("t"));
        if (type == QLatin1String("inlineStr"))
            return m_inline.isEmpty() ? std::nullopt : std::optional(Cell{Cell::Kind::Text, unescaped(m_inline)});
        const std::optional<Cell> unanswered = m_hasFormula ? std::optional(Cell{Cell::Kind::Unanswered}) : std::nullopt;
        // LibreOffice and Excel both write an empty value for a formula whose answer is empty
        // text, which is an answer.
        if (!m_value)
            return unanswered;
        if (type == QLatin1String("s")) {
            bool ok = false;
            const int i = m_value->toInt(&ok);
            return ok && i >= 0 && i < m_strings.size() ? std::optional(Cell{Cell::Kind::Text, m_strings[i]}) : std::nullopt;
        }
        if (type == QLatin1String("str"))
            return m_value->isEmpty() ? std::nullopt : std::optional(Cell{Cell::Kind::Text, unescaped(*m_value)});
        if (type == QLatin1String("b"))
            return Cell{Cell::Kind::Flag, {}, *m_value == QLatin1String("1") || *m_value == QLatin1String("true") ? 1.0 : 0.0};
        if (type == QLatin1String("e"))
            return Cell{Cell::Kind::Error};
        if (type == QLatin1String("d"))
            return Cell{Cell::Kind::Text, m_value->left(10)};
        bool ok = false;
        const double number = m_value->toDouble(&ok);
        if (!ok || !std::isfinite(number))
            return unanswered;
        return Cell{Cell::Kind::Number, {}, number, m_styles.value(intAttribute(a, QLatin1StringView("s")).value_or(-1), NumberStyle::Plain)};
    }

    void endRow()
    {
        if (m_cells.isEmpty())
            return;
        if (!m_header) {
            if (const Csv::Header head(texts(m_cells)); head.isTaskTable()) {
                m_header = head;
                m_rows.clear();
                return;
            }
        }
        if (m_rows.size() >= kRowLimit) {
            m_isTooLong = true;
            return;
        }
        m_rows.push_back({m_row, m_level, m_cells});
    }

    QStringList texts(const Cells &cells) const
    {
        QStringList out;
        for (auto it = cells.cbegin(); it != cells.cend(); ++it) {
            while (out.size() < it.key())
                out << QString();
            out << textOf(*it, m_header ? m_header->fieldAt(it.key()) : std::nullopt, m_is1904);
        }
        return out;
    }

    // A cell merged down several rows says the same of each: whose they are, or when. A name or
    // an ID is one row's.
    void fillMerged(const Csv::Header &head)
    {
        QSet<int> shared;
        for (auto it = head.columns.cbegin(); it != head.columns.cend(); ++it)
            if (it.key() != Field::Id && it.key() != Field::UniqueId && it.key() != Field::Name)
                shared.insert(it.value());
        for (const auto &[index, m] : head.markers)
            shared.insert(index);
        for (const int index : head.notes)
            shared.insert(index);
        QHash<int, int> places;
        for (int i = 0; i < m_rows.size(); ++i)
            if (!places.contains(m_rows[i].number))
                places.insert(m_rows[i].number, i);
        // Merged cells never overlap, so one that does is passed over: a file full of them would
        // otherwise take its time.
        std::sort(m_merges.begin(), m_merges.end(),
                  [](const Merge &a, const Merge &b) { return std::tie(a.column, a.first) < std::tie(b.column, b.first); });
        QHash<int, int> covered;
        for (const Merge &m : std::as_const(m_merges)) {
            if (!shared.contains(m.column) || !places.contains(m.first) || covered.value(m.column, -1) >= m.first)
                continue;
            covered.insert(m.column, m.last);
            const int first = places.value(m.first);
            const auto top = m_rows[first].cells.constFind(m.column);
            if (top == m_rows[first].cells.cend())
                continue;
            const Cell cell = *top;
            for (int i = first + 1; i < m_rows.size() && m_rows[i].number > m.first && m_rows[i].number <= m.last; ++i)
                if (!m_rows[i].cells.contains(m.column))
                    m_rows[i].cells.insert(m.column, cell);
        }
    }

    const QStringList &m_strings;
    const QVector<NumberStyle> &m_styles;
    const bool m_is1904;

    QVector<Row> m_rows;
    QVector<Merge> m_merges;
    std::optional<Csv::Header> m_header;
    bool m_isTooLong = false;

    int m_row = -1, m_column = -1, m_level = 0;
    Cells m_cells;
    std::optional<QString> m_value;
    QString m_inline;
    bool m_hasFormula = false, m_isPhonetic = false;
};

// ---------------------------------------------------------------------------------------
// The workbook. Each step returns false, with `error` saying why, when it can't be read.

class Workbook
{
public:
    Workbook(const QByteArray &data, qint64 limit) : m_files(data, limit) {}

    QString error;

    bool open()
    {
        const auto root = relationships(QString());
        const QString main = path(root, QLatin1String("/officeDocument"));
        if (!error.isEmpty() || main.isEmpty())
            return fail();
        const auto parts = relationships(main);
        if (!error.isEmpty())
            return false;

        QVector<QPair<QString, QString>> found; // name and relationship
        Parser p;
        p.onEnd = [&](QStringView e, const Attributes &a, const QString &) {
            if (e == QLatin1String("workbookPr")) {
                const QStringView v = a.value(QLatin1String("date1904"));
                m_is1904 = v == QLatin1String("1") || v == QLatin1String("true");
            } else if (e == QLatin1String("sheet")) {
                // A sheet somebody hid isn't what they mean to import.
                if (const QStringView state = a.value(QLatin1String("state")); !state.isEmpty() && state != QLatin1String("visible"))
                    return;
                for (const QXmlStreamAttribute &each : a)
                    if (each.name() == QLatin1String("id") && !each.prefix().isEmpty())
                        found.push_back({attribute(a, QLatin1StringView("name")), each.value().toString()});
            }
        };
        if (!parse(main, p))
            return false;
        for (const auto &[name, id] : std::as_const(found))
            for (const Relationship &r : parts)
                if (r.id == id && r.type.endsWith(QLatin1String("/worksheet"))) {
                    m_sheets.push_back({name, r.path});
                    break;
                }
        const QString strings = path(parts, QLatin1String("/sharedStrings")), styles = path(parts, QLatin1String("/styles"));
        return (strings.isEmpty() || readStrings(strings)) && (styles.isEmpty() || readStyles(styles));
    }

    // The plan on `preferred`, or else on the first sheet, in the order of their tabs, with a task
    // table on it.
    Project plan(const QString &preferred)
    {
        std::stable_partition(m_sheets.begin(), m_sheets.end(), [&](const auto &s) { return s.first == preferred; });
        bool wasTooLong = false;
        for (const auto &[name, path] : std::as_const(m_sheets)) {
            const auto data = file(path);
            if (!data)
                return {};
            SheetReader reader(m_strings, m_styles, m_is1904);
            if (!reader.read(*data)) {
                fail();
                return {};
            }
            if (!reader.header())
                continue;
            if (reader.isTooLong()) {
                wasTooLong = true;
                continue;
            }
            Project p = reader.project(error);
            p.sheet = name;
            return p;
        }
        error = wasTooLong ? kTooLarge
                           : QStringLiteral("That workbook has no sheet with a table of tasks. Gantlett looks for a row that names the "
                                            "columns, with at least a name (such as Task) and a date (such as Start or Due Date), on a "
                                            "sheet that isn’t hidden.");
        return {};
    }

private:
    struct Relationship {
        QString id, type, path;
    };

    bool fail()
    {
        if (error.isEmpty())
            error = kUnreadable;
        return false;
    }

    static QString path(const QVector<Relationship> &all, QLatin1String type)
    {
        for (const Relationship &r : all)
            if (r.type.endsWith(type))
                return r.path;
        return {};
    }

    std::optional<QByteArray> file(const QString &path)
    {
        const auto data = m_files.file(path);
        if (!data) {
            error = m_files.problem() == ZipReader::Problem::TooLarge ? kTooLarge : kUnreadable;
        }
        return data;
    }

    bool parse(const QString &path, const Parser &p)
    {
        const auto data = file(path);
        return data && (p.read(*data) || fail());
    }

    // What a part of the workbook refers to inside the file. A link to anything outside it is
    // passed over.
    QVector<Relationship> relationships(const QString &part)
    {
        const qsizetype slash = part.lastIndexOf(QLatin1Char('/'));
        const QString folder = part.left(std::max<qsizetype>(slash, 0)), name = part.mid(slash + 1);
        QVector<Relationship> out;
        Parser p;
        p.onEnd = [&](QStringView e, const Attributes &a, const QString &) {
            const QString target = attribute(a, QLatin1StringView("Target"));
            if (e != QLatin1String("Relationship") || a.value(QLatin1String("TargetMode")) == QLatin1String("External") || target.isEmpty())
                return;
            QStringList steps = target.startsWith(QLatin1Char('/')) ? QStringList() : folder.split(QLatin1Char('/'), Qt::SkipEmptyParts);
            for (const QString &step : target.split(QLatin1Char('/'), Qt::SkipEmptyParts)) {
                if (step == QLatin1String(".."))
                    steps.isEmpty() ? void() : steps.removeLast();
                else if (step != QLatin1String("."))
                    steps << step;
            }
            out.push_back({attribute(a, QLatin1StringView("Id")), attribute(a, QLatin1StringView("Type")), steps.join(QLatin1Char('/'))});
        };
        parse((folder.isEmpty() ? QString() : folder + QLatin1Char('/')) + QStringLiteral("_rels/") + name + QStringLiteral(".rels"), p);
        return out;
    }

    bool readStrings(const QString &path)
    {
        QString text;
        bool isPhonetic = false;
        Parser p;
        p.onStart = [&](QStringView e, const Attributes &) {
            if (e == QLatin1String("rPh"))
                isPhonetic = true;
        };
        p.onEnd = [&](QStringView e, const Attributes &, const QString &content) {
            if (e == QLatin1String("t")) {
                if (!isPhonetic)
                    text += content;
            } else if (e == QLatin1String("rPh")) {
                isPhonetic = false;
            } else if (e == QLatin1String("si")) {
                m_strings << unescaped(text);
                text.clear();
            }
        };
        return parse(path, p);
    }

    bool readStyles(const QString &path)
    {
        QHash<int, NumberStyle> custom;
        QVector<int> ids;
        bool isCells = false;
        Parser p;
        p.onStart = [&](QStringView e, const Attributes &a) {
            const auto id = intAttribute(a, QLatin1StringView("numFmtId"));
            if (e == QLatin1String("cellXfs"))
                isCells = true;
            else if (e == QLatin1String("xf") && isCells)
                ids.push_back(id.value_or(0));
            else if (e == QLatin1String("numFmt") && id && a.hasAttribute(QLatin1String("formatCode")))
                custom.insert(*id, formatStyle(attribute(a, QLatin1StringView("formatCode"))));
        };
        p.onEnd = [&](QStringView e, const Attributes &, const QString &) {
            if (e == QLatin1String("cellXfs"))
                isCells = false;
        };
        if (!parse(path, p))
            return false;
        for (const int id : std::as_const(ids))
            m_styles.push_back(custom.contains(id) ? custom.value(id) : builtInStyle(id));
        return true;
    }

    ZipReader m_files;
    QStringList m_strings;
    QVector<NumberStyle> m_styles;
    bool m_is1904 = false;
    QVector<QPair<QString, QString>> m_sheets; // name and path

public:
    ZipReader::Problem problem() const { return m_files.problem(); }
};

} // namespace

QDate day(double serial, bool is1904)
{
    // A time of day is dropped, half a second being taken for rounding.
    if (!std::isfinite(serial) || serial < 0 || serial >= 2'958'466)
        return {};
    qint64 days = qint64(std::floor(serial + 0.5 / 86'400));
    if (is1904)
        days += 1462;
    else if (days == 0 || days == 60)
        return {};
    else if (days < 60)
        days += 1;
    const QDate d = QDate(1899, 12, 30).addDays(days);
    return d.year() <= 9999 ? d : QDate();
}

NumberStyle builtInStyle(int id)
{
    auto in = [id](int from, int to) { return id >= from && id <= to; };
    if (in(9, 10))
        return NumberStyle::Percent;
    if (in(14, 17) || id == 22 || in(27, 31) || id == 36 || in(50, 58))
        return NumberStyle::Date;
    if (in(18, 21) || in(32, 35) || in(45, 47))
        return NumberStyle::Time;
    return NumberStyle::Plain;
}

NumberStyle formatStyle(const QString &code)
{
    QString letters, bracket;
    bool isQuoted = false, isBracketed = false, skips = false;
    for (const QChar c : code.toLower()) {
        if (skips) {
            skips = false;
        } else if (c == QLatin1Char('"') && !isBracketed) {
            isQuoted = !isQuoted;
        } else if (isQuoted) {
            continue;
        } else if (c == QLatin1Char('[')) {
            isBracketed = true;
            bracket.clear();
        } else if (c == QLatin1Char(']')) {
            isBracketed = false;
            // Hours past a day's worth: [h]:mm.
            if (!bracket.isEmpty() && QStringLiteral("hms").contains(bracket[0]) && bracket.count(bracket[0]) == bracket.size())
                letters += bracket;
        } else if (isBracketed) {
            bracket += c;
        } else if (c == QLatin1Char('\\') || c == QLatin1Char('_') || c == QLatin1Char('*')) {
            skips = true;
        } else if (c == QLatin1Char(';')) {
            break;
        } else {
            letters += c;
        }
    }
    auto has = [&](char a, char b) { return letters.contains(QLatin1Char(a)) || letters.contains(QLatin1Char(b)); };
    if (letters.contains(QLatin1String("general")))
        return NumberStyle::Plain;
    if (has('y', 'd'))
        return NumberStyle::Date;
    if (has('h', 's'))
        return NumberStyle::Time;
    if (letters.contains(QLatin1Char('m')))
        return NumberStyle::Date;
    return letters.contains(QLatin1Char('%')) ? NumberStyle::Percent : NumberStyle::Plain;
}

Project read(const QByteArray &data, QString &error, const QString &sheet, qint64 unpackedLimit)
{
    // Excel's older format, and also how a password-protected workbook is wrapped.
    if (data.startsWith("\xD0\xCF\x11\xE0")) {
        error = QStringLiteral("That workbook has a password, or was saved in Excel’s older .xls format. In Excel, take off the password "
                               "or save it as an Excel Workbook (.xlsx), then import it again.");
        return {};
    }
    if (data.size() > kSizeLimit) {
        error = kTooLarge;
        return {};
    }
    Workbook workbook(data, unpackedLimit);
    if (workbook.problem() == ZipReader::Problem::Encrypted) {
        error = QStringLiteral("That workbook has a password. Take it off in Excel, then import it again.");
        return {};
    }
    Project p;
    if (workbook.open())
        p = workbook.plan(sheet);
    error = workbook.error;
    return p;
}

} // namespace Interchange::Xlsx
