#pragma once

#include "model/Themes.h"
#include "model/Types.h"

#include <QColor>
#include <QLineF>
#include <QPainterPath>
#include <QPolygonF>
#include <QRectF>
#include <QString>
#include <QVector>
#include <optional>

// Writes shapes as DrawingML, PowerPoint's own markup, from positions on the chart's page (the
// Mac's PPTXDrawing): `crop` is the part of the page the slide shows, and `scale` what it's
// drawn at. Knows nothing of charts, which is PptxChartRenderer's job.
class PptxDrawing {
public:
    PptxDrawing(const QRectF &crop, double scale) : m_crop(crop), m_scale(scale) {}

    // Something drawn: what PowerPoint knows it by, and the page it covers.
    struct Node {
        int id = 0;
        QRectF frame;
        QString xml;
    };
    // One path of a freeform.
    struct Part {
        QPainterPath path;
        bool filled = true;
        bool stroked = false;
    };
    struct Geometry {
        enum Kind { Rect, Rounded, Ellipse, Diamond, Triangle, Paths } kind = Rect; // Triangle: point down, as a milestone's is
        QRectF frame;
        double radius = 0;
        QVector<Part> parts;

        static Geometry rect(const QRectF &r) { return {Rect, r, 0, {}}; }
        static Geometry rounded(const QRectF &r, double radius) { return {radius > 0 ? Rounded : Rect, r, radius, {}}; }
        static Geometry ellipse(const QRectF &r) { return {Ellipse, r, 0, {}}; }
        static Geometry diamond(const QRectF &r) { return {Diamond, r, 0, {}}; }
        static Geometry triangle(const QRectF &r) { return {Triangle, r, 0, {}}; }
        // A freeform whose frame is the paths' own bounds, or `frame`. Links attach to the
        // middles of its frame's sides.
        static Geometry paths(const QVector<Part> &parts, const std::optional<QRectF> &frame = std::nullopt);
    };
    enum class ArrowHead { None, Triangle, Open };
    struct Stroke {
        QString paint; // a fill, from PptxColours
        double width = 1;
        QVector<double> dash = {}; // lengths on and off, in points
        bool roundEnds = false;
        bool mitred = false;
        ArrowHead head = ArrowHead::None;
        double headLength = 8; // how long the head should be, in points on the page
    };
    struct Run {
        QString text;
        QString paint;
        double size = 12;
        bool bold = false;
        bool italic = false;
        bool underline = false;
        bool strikethrough = false;
        std::optional<QString> family = {}; // none for the deck's own font
    };
    struct Text {
        QVector<QVector<Run>> paragraphs = {};
        HAlign horizontal = HAlign::Left;
        VAlign vertical = VAlign::Middle;
        double left = 0, top = 0, right = 0, bottom = 0;
        bool wraps = false;
        double lineSpacing = 1;
    };
    struct Options {
        double rotation = 0;
        QString description = {};
        bool isTextBox = false;
        bool isTitle = false;
        bool locked = false;
    };

    // With no fill or stroke when they're empty.
    Node shape(const QString &name, const Geometry &geometry, const QString &fill, const std::optional<Stroke> &stroke,
               const std::optional<Text> &text, const Options &options);
    Node line(const QString &name, const QLineF &line, const Stroke &stroke);

    // An end of a link: the shape it's attached to, and which side, as its number among the
    // shape's connection points.
    struct End {
        int shape = 0;
        int site = 0;
    };
    // A link with its bends where `route` has them, as PowerPoint's elbow connector: along,
    // across, and along again, or twice that for a route that doubles back.
    Node connector(const QString &name, const QPolygonF &route, const std::optional<End> &from, const std::optional<End> &to,
                   const Stroke &stroke);
    // `nodes` as one object, or nothing for none. Its frame is theirs, unless `frame` says what
    // a turned one turns about.
    std::optional<Node> group(const QString &name, const QVector<Node> &nodes, const Options &options,
                              const std::optional<QRectF> &frame = std::nullopt);

private:
    QRectF m_crop;
    double m_scale;
    int m_lastID = 1;

    int units(double length) const; // a length on the page, in the slide's units
    QString transform(const QRectF &frame, double rotation, bool flipH, bool flipV, bool isGroup) const;
    QString markup(const Geometry &geometry) const;
    QString commands(const QPainterPath &path, const QPointF &origin) const;
    QString ink(const std::optional<Stroke> &stroke) const;
    QString body(const Text &text) const;
    QString markup(const Run &run) const;
};

// A chart's colours as a deck's (the Mac's PPTXColours): the palette's first six slots are the
// accents, its last the second text colour, and the page and its ink the background and text.
// An object in one of them is linked to it, so it follows the deck's theme.
struct PptxColours {
    explicit PptxColours(const ChartTheme &theme);

    QVector<QColor> palette;
    QColor page;
    QColor ink;
    // Over every colour's own: an item's opacity, while it's being drawn.
    double fade = 1;

    static QString hex(const QColor &color);
    // The deck's name for a colour of the palette it has room for, or empty.
    QString slot(const QColor &color) const;

    QString pageFill(double opacity = 1) const { return scheme(QStringLiteral("bg1"), opacity); }
    QString inkFill(double opacity = 1) const { return scheme(QStringLiteral("tx1"), opacity); }
    // `color`, with `opacity` over its own.
    QString solid(const QColor &color, double opacity = 1) const;
    // `shade`, which the chart made from `color` by lightening or darkening it, linked as `color` is.
    QString shaded(const QColor &color, const QColor &shade) const;
    struct Stop {
        double at = 0;
        QString color; // from mark()
    };
    // Stops along a line at `angle`, clockwise from left to right.
    static QString gradient(const QVector<Stop> &stops, double angle);
    // `color` with each of its parts multiplied and added to, which is how the chart lightens
    // and darkens. A linked colour says it in hue, saturation, and lightness, which are all a
    // deck's colours can be changed by.
    QString mark(const QColor &color, double times, double plus, double opacity) const;

private:
    QString scheme(const QString &name, double opacity) const;
    QString alpha(double opacity) const;
};
