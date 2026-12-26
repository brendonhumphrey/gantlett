#include "ChartOperation.h"

#include <QJsonArray>
#include <cmath>

namespace AI {

namespace {

struct KindName {
    OperationKind kind;
    const char *name;
};

constexpr KindName kKinds[] = {
    {OperationKind::AddItem, "addItem"},
    {OperationKind::UpdateItem, "updateItem"},
    {OperationKind::DeleteItem, "deleteItem"},
    {OperationKind::AddDependency, "addDependency"},
    {OperationKind::RemoveDependency, "removeDependency"},
    {OperationKind::SetProjectSpan, "setProjectSpan"},
    {OperationKind::AddResource, "addResource"},
    {OperationKind::UpdateResource, "updateResource"},
    {OperationKind::DeleteResource, "deleteResource"},
    {OperationKind::AllocateResource, "allocateResource"},
    {OperationKind::DeallocateResource, "deallocateResource"},
    {OperationKind::LevelResources, "levelResources"},
    {OperationKind::SetBaseline, "setBaseline"},
    {OperationKind::ClearBaseline, "clearBaseline"},
    {OperationKind::CompareBaseline, "compareBaseline"},
    {OperationKind::ImportChart, "importChart"},
    {OperationKind::DistributeHorizontally, "distributeHorizontally"},
    {OperationKind::DistributeVertically, "distributeVertically"},
    {OperationKind::SortRowsByStart, "sortRowsByStart"},
    {OperationKind::RemoveEmptyRows, "removeEmptyRows"},
    {OperationKind::AddSheet, "addSheet"},
    {OperationKind::RenameSheet, "renameSheet"},
    {OperationKind::DuplicateSheet, "duplicateSheet"},
    {OperationKind::AddMarker, "addMarker"},
    {OperationKind::UpdateMarker, "updateMarker"},
    {OperationKind::DeleteMarker, "deleteMarker"},
    {OperationKind::SetMarker, "setMarker"},
    {OperationKind::ClearMarker, "clearMarker"},
    {OperationKind::SetTheme, "setTheme"},
    {OperationKind::SetColorRule, "setColorRule"},
    {OperationKind::SetPage, "setPage"},
    {OperationKind::SetHolidays, "setHolidays"},
    {OperationKind::AddSwimlane, "addSwimlane"},
    {OperationKind::UpdateSwimlane, "updateSwimlane"},
    {OperationKind::DeleteSwimlane, "deleteSwimlane"},
};

std::optional<QString> str(const QJsonObject &o, const char *k)
{
    const QJsonValue v = o.value(QLatin1String(k));
    return v.isString() ? std::optional(v.toString()) : std::nullopt;
}

std::optional<double> num(const QJsonObject &o, const char *k)
{
    const QJsonValue v = o.value(QLatin1String(k));
    if (v.isDouble())
        return v.toDouble();
    // A model sometimes quotes a number; accept it rather than drop the field.
    if (v.isString()) {
        bool ok = false;
        const double d = v.toString().toDouble(&ok);
        if (ok)
            return d;
    }
    return std::nullopt;
}

std::optional<int> integer(const QJsonObject &o, const char *k)
{
    const auto d = num(o, k);
    return d && std::isfinite(*d) ? std::optional(int(std::lround(*d))) : std::nullopt;
}

std::optional<bool> boolean(const QJsonObject &o, const char *k)
{
    const QJsonValue v = o.value(QLatin1String(k));
    return v.isBool() ? std::optional(v.toBool()) : std::nullopt;
}

std::optional<QStringList> strings(const QJsonObject &o, const char *k)
{
    const QJsonValue v = o.value(QLatin1String(k));
    if (!v.isArray())
        return std::nullopt;
    QStringList out;
    for (const QJsonValue &e : v.toArray())
        if (e.isString())
            out << e.toString();
    return out;
}

} // namespace

std::optional<OperationKind> operationKind(const QString &raw)
{
    for (const KindName &k : kKinds)
        if (raw == QLatin1String(k.name))
            return k.kind;
    return std::nullopt;
}

QString operationName(OperationKind kind)
{
    for (const KindName &k : kKinds)
        if (k.kind == kind)
            return QLatin1String(k.name);
    return {};
}

std::optional<ChartOperation> ChartOperation::fromJson(const QJsonObject &o)
{
    const auto op = operationKind(o.value(QStringLiteral("op")).toString());
    if (!op)
        return std::nullopt;
    ChartOperation c;
    c.op = *op;
    c.sheet = str(o, "sheet");
    c.sheetKey = str(o, "sheetKey");
    c.ref = str(o, "ref");
    c.key = str(o, "key");
    c.kind = str(o, "kind");
    c.name = str(o, "name");
    c.parent = str(o, "parent");
    c.row = integer(o, "row");
    c.lane = str(o, "lane");
    c.rows = integer(o, "rows");
    c.position = integer(o, "position");
    c.startDay = num(o, "startDay");
    c.startDate = str(o, "startDate");
    c.durationDays = num(o, "durationDays");
    c.durationWeeks = num(o, "durationWeeks");
    c.notes = str(o, "notes");
    c.color = str(o, "color");
    c.sizeScale = num(o, "sizeScale");
    c.rotation = num(o, "rotation");
    c.horizontalTextAlign = str(o, "horizontalTextAlign");
    c.verticalTextAlign = str(o, "verticalTextAlign");
    c.heightRows = num(o, "heightRows");
    c.lineWeight = num(o, "lineWeight");
    c.gradientColor = str(o, "gradientColor");
    c.gradientAngle = num(o, "gradientAngle");
    c.filled = boolean(o, "filled");
    c.showOnTimeline = boolean(o, "showOnTimeline");
    c.labelPosition = str(o, "labelPosition");
    c.allocatedHours = num(o, "allocatedHours");
    c.percentComplete = num(o, "percentComplete");
    c.deadline = str(o, "deadline");
    c.repeats = str(o, "repeats");
    c.locked = boolean(o, "locked");
    c.resources = strings(o, "resources");
    c.resource = str(o, "resource");
    c.resourceKey = str(o, "resourceKey");
    c.availability = num(o, "availability");
    c.hoursPerDay = num(o, "hoursPerDay");
    c.workingDays = strings(o, "workingDays");
    if (o.value(QStringLiteral("leave")).isArray()) {
        QVector<ChartOperation::LeaveValue> leave;
        for (const QJsonValue &v : o.value(QStringLiteral("leave")).toArray()) {
            const QJsonObject p = v.toObject();
            leave.push_back({p.value(QStringLiteral("from")).toString(), p.value(QStringLiteral("to")).toString(),
                             p.value(QStringLiteral("note")).toString()});
        }
        c.leave = leave;
    }
    c.from = str(o, "from");
    c.to = str(o, "to");
    c.type = str(o, "type");
    c.lagDays = num(o, "lagDays");
    c.marker = str(o, "marker");
    c.markerKey = str(o, "markerKey");
    c.markerKind = str(o, "markerKind");
    c.levels = strings(o, "levels");
    c.dropLevel = str(o, "dropLevel");
    c.glyph = str(o, "glyph");
    c.description = str(o, "description");
    c.level = str(o, "level");
    c.note = str(o, "note");
    c.overridePerson = boolean(o, "overridePerson");
    c.theme = str(o, "theme");
    c.restyle = boolean(o, "restyle");
    c.rule = str(o, "rule");
    c.showTitleBlock = boolean(o, "showTitleBlock");
    c.title = str(o, "title");
    c.subtitle = str(o, "subtitle");
    c.titleDate = str(o, "titleDate");
    c.titleDateValue = str(o, "titleDateValue");
    c.slideFrame = str(o, "slideFrame");
    c.showLabelColumn = boolean(o, "showLabelColumn");
    c.labelColumnWidth = num(o, "labelColumnWidth");
    if (o.value(QStringLiteral("holidays")).isArray()) {
        QVector<QPair<QString, QString>> holidays;
        for (const QJsonValue &v : o.value(QStringLiteral("holidays")).toArray()) {
            const QJsonObject h = v.toObject();
            holidays.push_back({h.value(QStringLiteral("date")).toString(), h.value(QStringLiteral("name")).toString()});
        }
        c.holidays = holidays;
    }
    c.hideWeekends = boolean(o, "hideWeekends");
    c.weekLabels = str(o, "weekLabels");
    // A month's number or its name; a number keeps its exact value for the applier to check.
    if (const QJsonValue v = o.value(QStringLiteral("fiscalYearStart")); v.isDouble())
        c.fiscalYearStart = QString::number(v.toDouble());
    else if (v.isString())
        c.fiscalYearStart = v.toString();
    c.labelShowsDates = boolean(o, "labelShowsDates");
    c.labelShowsDuration = boolean(o, "labelShowsDuration");
    c.labelShowsProgress = boolean(o, "labelShowsProgress");
    if (const QJsonValue v = o.value(QStringLiteral("themeSettings")); v.isObject())
        c.themeSettings = v.toObject();
    c.projectStartDate = str(o, "projectStartDate");
    c.projectEndDate = str(o, "projectEndDate");
    c.items = strings(o, "items");
    c.format = str(o, "format");
    c.content = str(o, "content");
    return c;
}

OperationBatch OperationBatch::fromJson(const QJsonObject &o)
{
    OperationBatch b;
    b.summary = o.value(QStringLiteral("summary")).toString();
    for (const QJsonValue &v : o.value(QStringLiteral("operations")).toArray())
        if (auto op = ChartOperation::fromJson(v.toObject()))
            b.operations.push_back(*op);
    return b;
}

// ---------------------------------------------------------------------------------------

HandleTable::HandleTable(const ChartModel &chart)
{
    for (int i = 0; i < chart.items.size(); ++i) {
        const GanttItem &it = chart.items[i];
        m_handles.insert(QStringLiteral("#%1").arg(i + 1), it.id);
        m_known.insert(it.id);
        m_names[normalize(it.name)].push_back(it.id);
    }
    for (int i = 0; i < chart.resources.size(); ++i) {
        const Resource &r = chart.resources[i];
        m_resourceHandles.insert(QStringLiteral("@%1").arg(i + 1), r.id);
        m_knownResources.insert(r.id);
        m_resourceNames[normalize(r.name)].push_back(r.id);
    }
    for (int i = 0; i < chart.markers.size(); ++i) {
        const MarkerDefinition &d = chart.markers[i];
        m_markerHandles.insert(QStringLiteral("%%1").arg(i + 1), d.id);
        m_knownMarkers.insert(d.id);
        m_markerNames[normalize(d.name)].push_back(d.id);
    }
}

void HandleTable::bindMarker(const QString &key, const QUuid &id)
{
    if (key.trimmed().isEmpty())
        return;
    m_markerKeys.insert(key.trimmed(), id);
    m_knownMarkers.insert(id);
}

HandleTable::Resolution HandleTable::resolveMarker(const QString &ref) const
{
    return lookup(ref.trimmed(), m_markerHandles, m_markerKeys, m_markerNames, m_knownMarkers);
}

void HandleTable::bind(const QString &key, const QUuid &id)
{
    m_keys.insert(key, id);
    m_known.insert(id);
}

void HandleTable::bindResource(const QString &key, const QUuid &id)
{
    m_resourceKeys.insert(key, id);
    m_knownResources.insert(id);
}

HandleTable::Resolution HandleTable::lookup(const QString &ref, const QHash<QString, QUuid> &handles,
                                            const QHash<QString, QUuid> &keys, const QHash<QString, QVector<QUuid>> &names,
                                            const QSet<QUuid> &known)
{
    if (handles.contains(ref))
        return {handles.value(ref)};
    if (keys.contains(ref))
        return {keys.value(ref)};
    const QString n = normalize(ref);
    if (names.contains(n)) {
        const auto &matches = names.value(n);
        return matches.size() == 1 ? Resolution{matches.first()} : Resolution{{}, Error::Ambiguous};
    }
    const QUuid uuid = QUuid::fromString(ref);
    if (!uuid.isNull() && known.contains(uuid))
        return {uuid};
    return {{}, Error::Unknown};
}

HandleTable::Resolution HandleTable::resolve(const QString &ref) const
{
    return lookup(ref, m_handles, m_keys, m_names, m_known);
}

HandleTable::Resolution HandleTable::resolveResource(const QString &ref) const
{
    return lookup(ref, m_resourceHandles, m_resourceKeys, m_resourceNames, m_knownResources);
}

} // namespace AI
