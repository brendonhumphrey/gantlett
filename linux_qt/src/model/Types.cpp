#include "Types.h"

namespace Kinds {

QString key(ItemKind kind)
{
    switch (kind) {
    case ItemKind::Task: return QStringLiteral("task");
    case ItemKind::Milestone: return QStringLiteral("milestone");
    case ItemKind::Summary: return QStringLiteral("summary");
    case ItemKind::Text: return QStringLiteral("text");
    case ItemKind::Separator: return QStringLiteral("separator");
    case ItemKind::TimeBar: return QStringLiteral("timeBar");
    case ItemKind::Callout: return QStringLiteral("callout");
    case ItemKind::TextBox: return QStringLiteral("textBox");
    case ItemKind::Box: return QStringLiteral("box");
    case ItemKind::Arrow: return QStringLiteral("arrow");
    }
    return {};
}

std::optional<ItemKind> fromKey(const QString &k)
{
    for (ItemKind kind : all)
        if (key(kind) == k)
            return kind;
    return std::nullopt;
}

QString displayName(ItemKind kind)
{
    switch (kind) {
    case ItemKind::Task: return QStringLiteral("Task");
    case ItemKind::Milestone: return QStringLiteral("Milestone");
    case ItemKind::Summary: return QStringLiteral("Summary");
    case ItemKind::Text: return QStringLiteral("Text");
    case ItemKind::Separator: return QStringLiteral("Separator");
    case ItemKind::TimeBar: return QStringLiteral("Time Bar");
    case ItemKind::Callout: return QStringLiteral("Callout");
    case ItemKind::TextBox: return QStringLiteral("Text Box");
    case ItemKind::Box: return QStringLiteral("Box");
    case ItemKind::Arrow: return QStringLiteral("Arrow");
    }
    return {};
}

bool isSchedule(ItemKind k)
{
    return k == ItemKind::Task || k == ItemKind::Milestone || k == ItemKind::Summary;
}

bool isConnectable(ItemKind k) { return k == ItemKind::Task || k == ItemKind::Milestone; }

bool isNestable(ItemKind k) { return isSchedule(k); }

bool isRowLocked(ItemKind k) { return isSchedule(k) || k == ItemKind::Separator; }

bool hasHorizontalResize(ItemKind k)
{
    return k == ItemKind::Task || k == ItemKind::Separator || k == ItemKind::Callout
        || k == ItemKind::TextBox || k == ItemKind::Box || k == ItemKind::Arrow;
}

bool hasVerticalResize(ItemKind k)
{
    return k != ItemKind::TimeBar && k != ItemKind::Arrow;
}

bool isRotatable(ItemKind k) { return k == ItemKind::Text || k == ItemKind::Arrow; }

bool isMultiline(ItemKind k)
{
    return k == ItemKind::Text || k == ItemKind::Callout || k == ItemKind::TextBox;
}

bool hasBoxText(ItemKind k) { return isMultiline(k); }

bool hasPointWidth(ItemKind k) { return k == ItemKind::Callout || k == ItemKind::TextBox || k == ItemKind::Arrow; }

bool hasFreeHeight(ItemKind k)
{
    return k == ItemKind::Text || k == ItemKind::Callout || k == ItemKind::TextBox || k == ItemKind::Box;
}

} // namespace Kinds

namespace DependencyTypes {

QString shortName(DependencyType type)
{
    switch (type) {
    case DependencyType::FinishToStart: return QStringLiteral("FS");
    case DependencyType::StartToStart: return QStringLiteral("SS");
    case DependencyType::FinishToFinish: return QStringLiteral("FF");
    case DependencyType::StartToFinish: return QStringLiteral("SF");
    }
    return {};
}

QString key(DependencyType t)
{
    switch (t) {
    case DependencyType::FinishToStart: return QStringLiteral("finishToStart");
    case DependencyType::StartToStart: return QStringLiteral("startToStart");
    case DependencyType::FinishToFinish: return QStringLiteral("finishToFinish");
    case DependencyType::StartToFinish: return QStringLiteral("startToFinish");
    }
    return {};
}

DependencyType fromKey(const QString &k)
{
    if (k == QLatin1String("startToStart")) return DependencyType::StartToStart;
    if (k == QLatin1String("finishToFinish")) return DependencyType::FinishToFinish;
    if (k == QLatin1String("startToFinish")) return DependencyType::StartToFinish;
    return DependencyType::FinishToStart;
}

QString displayName(DependencyType t)
{
    switch (t) {
    case DependencyType::FinishToStart: return QStringLiteral("Finish to Start");
    case DependencyType::StartToStart: return QStringLiteral("Start to Start");
    case DependencyType::FinishToFinish: return QStringLiteral("Finish to Finish");
    case DependencyType::StartToFinish: return QStringLiteral("Start to Finish");
    }
    return {};
}

QString explanation(DependencyType t)
{
    switch (t) {
    case DependencyType::FinishToStart: return QStringLiteral("The successor starts no earlier than the predecessor finishes.");
    case DependencyType::StartToStart: return QStringLiteral("The successor starts no earlier than the predecessor starts.");
    case DependencyType::FinishToFinish: return QStringLiteral("The successor finishes no earlier than the predecessor finishes.");
    case DependencyType::StartToFinish: return QStringLiteral("The successor finishes no earlier than the predecessor starts.");
    }
    return {};
}

bool predecessorUsesFinish(DependencyType t)
{
    return t == DependencyType::FinishToStart || t == DependencyType::FinishToFinish;
}

bool successorUsesFinish(DependencyType t)
{
    return t == DependencyType::FinishToFinish || t == DependencyType::StartToFinish;
}

DependencyType fromEnds(bool predFinish, bool succFinish)
{
    if (predFinish)
        return succFinish ? DependencyType::FinishToFinish : DependencyType::FinishToStart;
    return succFinish ? DependencyType::StartToFinish : DependencyType::StartToStart;
}

} // namespace DependencyTypes
