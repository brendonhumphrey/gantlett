#pragma once

#include "model/Resource.h"
#include "model/Themes.h"
#include "model/Types.h"

#include <QIcon>

// Icons drawn in code so the app has no image assets to ship. They're painted when shown, not
// ahead of time, so they're sharp at any scale factor and follow the desktop between light and dark.
namespace Icons {

// Each kind's palette glyph, in the theme's colour for it (the Mac's PaletteGlyph).
QIcon kind(ItemKind kind, const ChartTheme &theme = ChartTheme::classic());

// The swimlane's palette glyph: two bands with their headings, in the theme's first two colours.
QIcon swimlane(const ChartTheme &theme = ChartTheme::classic());

enum class Tool {
    Undo, Redo, ZoomIn, ZoomOut, RowTaller, RowShorter, Inspector,
    AlignLeft, AlignHCenter, AlignRight, AlignTop, AlignMiddle, AlignBottom, MatchWidth, MatchHeight,
    TextLeft, TextCenter, TextRight, TextTop, TextMiddle, TextBottom,
    ResourceGraph, LevelResources, CriticalPath, Timeline, Navigator, Baseline,
    ZoomToFit, GoToToday, Add, Close, Find, Filter, AttachImage, AttachFolder, Send,
};
// In the desktop's own ink, unless given a colour.
QIcon tool(Tool t, const QColor &color = {});

// Gantlett's mark on its indigo field: the app icon's geometry (the Mac's Branding.swift and
// AppIcon.icon). Change one, change the others.
QIcon app();

// A resource's badge: its initials on a circle of its colour, as on task bars.
QIcon resourceBadge(const Resource &r, int size = 22);

} // namespace Icons
