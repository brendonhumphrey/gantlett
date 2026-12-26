#pragma once

#include "model/ChartModel.h"

#include <QRectF>
#include <QSet>

class QPainter;

// The timeline: a band across the top of the page,
// above the date header (the Mac's TimelineLayout and TimelineLayer). A compact roll-up of
// just the tasks, summaries, and milestones somebody flagged: tasks and summaries as
// labelled bars on a pale backdrop spanning the project, milestones as diamonds in lanes
// above it, all on the chart's own time axis. Items pack into as few lanes as their labels
// allow; a label that won't fit inside its bar sits beside it and counts in the packing.
namespace Timeline {

inline const QColor kGrid{0x8E, 0x8E, 0x93};

struct Layout {
    static constexpr double kTitleHeight = 18;
    static constexpr double kMilestoneLaneHeight = 26;
    static constexpr double kBarLaneHeight = 30;
    static constexpr double kBarInset = 2;
    static constexpr double kBackdropPadding = 4;
    static constexpr double kBottomInset = 8;
    static constexpr double kDiamondSize = 11;
    static constexpr double kNameFontSize = 10;
    static constexpr double kDateFontSize = 8.5;
    static constexpr double kTitleFontSize = 10;
    static constexpr double kLabelPadding = 5;
    static constexpr double kLaneGap = 8;

    struct Bar {
        QUuid id;
        QRectF rect;
        QString name, dates;
        QColor color;
        bool labelInside = false;
        double labelX = 0;
        QRectF extent; // bar plus a beside-it label, for hit testing
    };
    struct Milestone {
        QUuid id;
        QPointF center;
        QString name, date;
        QColor color;
        double labelX = 0;
        QRectF extent;
    };

    QRectF band;
    QRectF backdrop;
    QVector<Bar> bars;
    QVector<Milestone> milestones;
    QString span; // "Start 4 May 2026  ·  Finish 3 May 2027"

    // x positions measure from `origin` (the page's first day) at `dayWidth`.
    // `leading` is where day 0's column starts across the page (ChartMetrics::leadingWidth).
    Layout(const ChartModel &m, const QDate &origin, double dayWidth, double leading = 0);
    double height() const { return band.height(); }
    bool isEmpty() const { return bars.isEmpty() && milestones.isEmpty(); }
    // The flagged item at a page point, milestones first (the smaller targets).
    QUuid itemAt(const QPointF &p) const;

    static QFont font(double size, bool semibold = false);
    static double textWidth(const QString &s, double size, bool semibold = false);
    // The band's own words, on its title's line and in its middle when nothing is on it.
    static QString title() { return QStringLiteral("Timeline"); }
    static QString emptyMessage();
    static constexpr double kTitleX = 6;
    double spanX() const { return kTitleX + textWidth(title(), kTitleFontSize, true) + 10; }
    // How far above and below an item's middle its name and dates are centred.
    static constexpr double kNameRise = 5.5;
    static constexpr double kDateDrop = 6;
    // White or black, for a label inside a bar.
    static QColor labelInk(const QColor &bar);
};

// Draws the band at the top of the page. `selected` outlines those items in the accent.
void paint(QPainter &p, const ChartModel &m, const QDate &origin, double dayWidth, const QSet<QUuid> *selected,
           double leading = 0);

// Whether a kind can go on the timeline: tasks, milestones, and summaries.
inline bool canShow(ItemKind k) { return Kinds::isSchedule(k); }

} // namespace Timeline
