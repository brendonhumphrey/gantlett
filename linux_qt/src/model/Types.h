#pragma once

#include <QString>
#include <optional>

// Every kind of object that can sit on a chart. Order is the palette order.
enum class ItemKind { Task, Milestone, Summary, Text, Separator, TimeBar, Callout, TextBox, Box, Arrow };

// The four standard relationship types. Each is a floor, never a tie: the successor
// is pushed later when it would break the rule but is never pulled earlier.
enum class DependencyType { FinishToStart, StartToStart, FinishToFinish, StartToFinish };

enum class HAlign { Left, Center, Right };
enum class VAlign { Top, Middle, Bottom };

namespace Kinds {

inline constexpr ItemKind all[] = {ItemKind::Task,      ItemKind::Milestone, ItemKind::Summary,
                                   ItemKind::Text,      ItemKind::Separator, ItemKind::TimeBar,
                                   ItemKind::Callout,   ItemKind::TextBox,   ItemKind::Box,
                                   ItemKind::Arrow};

QString key(ItemKind kind);                      // stable file-format key, e.g. "timeBar"
std::optional<ItemKind> fromKey(const QString &key);
QString displayName(ItemKind kind);              // "Time Bar"

// Scheduling primitives: their canvas position *is* the schedule.
bool isSchedule(ItemKind kind);
// Can carry a dependency (summaries can't: their span is derived).
bool isConnectable(ItemKind kind);
// Can be nested under a summary task.
bool isNestable(ItemKind kind);
// Vertical size is a sizeScale capped to roughly one row (vs. free heightRows).
bool isRowLocked(ItemKind kind);
bool hasHorizontalResize(ItemKind kind);
bool hasVerticalResize(ItemKind kind);
bool isRotatable(ItemKind kind);
bool isMultiline(ItemKind kind);
// Kinds whose text has a block alignment (horizontal and vertical) inside a box.
bool hasBoxText(ItemKind kind);
// Width kept in points (GanttItem::widthPoints) rather than as a duration.
bool hasPointWidth(ItemKind kind);
// Height kept as a free heightRows value (text, callout, text box, box). A box's is whole
// rows from the top of its row; the others' is a multiple of a fraction of a row.
bool hasFreeHeight(ItemKind kind);

} // namespace Kinds

namespace DependencyTypes {
QString key(DependencyType type);
QString shortName(DependencyType type); // "FS", as MS Project writes it
DependencyType fromKey(const QString &key);
QString displayName(DependencyType type);
// The rule in plain terms, for the inspector: "The successor starts no earlier than…".
QString explanation(DependencyType type);
bool predecessorUsesFinish(DependencyType type);
bool successorUsesFinish(DependencyType type);
DependencyType fromEnds(bool predecessorFinish, bool successorFinish);
} // namespace DependencyTypes
