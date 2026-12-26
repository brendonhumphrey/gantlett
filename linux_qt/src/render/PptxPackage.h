#pragma once

#include <QByteArray>
#include <QPair>
#include <QSizeF>
#include <QString>
#include <QStringList>
#include <QVector>

// The file a PowerPoint slide is saved in (docs/spec/powerpoint.md; the Mac's PPTXPackage): one
// slide's shapes, drawn by PptxChartRenderer, with the fixed parts round them that make a deck
// PowerPoint will open. Everything is written by hand, so there's no Office library to need.
struct PptxPackage {
    // The deck's colours, as six-digit hex: the chart's own palette (see PptxColours).
    struct Theme {
        QString name;
        QString page;
        QString ink;
        QString secondInk;
        QString secondPage;
        QStringList accents; // six of them
        QString font;
    };
    struct Part {
        QString path;
        QString content;
    };

    // English Metric Units, PowerPoint's own, in a point.
    static constexpr double kUnitsPerPoint = 12700;

    QString title;
    QSizeF size; // the slide, in points
    Theme theme;
    QString shapes; // the slide's, as DrawingML

    QByteArray data() const;
    // Every file in the package, in the order they're written.
    QVector<Part> parts() const;

    // For text or an attribute, without the control characters XML can't hold.
    static QString escape(const QString &text);
    // A zip archive of `files`, compressed where that helps. The dates are all the format's
    // first, so the same chart always gives the same file.
    static QByteArray zip(const QVector<QPair<QString, QByteArray>> &files);
    static quint32 crc32(const QByteArray &data);
};
