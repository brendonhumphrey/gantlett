#pragma once

#include "model/Themes.h"

#include <QColor>
#include <QPlainTextEdit>
#include <QToolButton>
#include <QWidget>
#include <functional>

class QDoubleSpinBox;
class QGridLayout;
class QSlider;
class QVBoxLayout;
class QLabel;

// A Keynote format-panel page: flat groups separated by inset hairlines, each with a small
// title and label-left/control-right rows.
class FormPage : public QWidget
{
    Q_OBJECT
public:
    explicit FormPage(QWidget *parent = nullptr);

    void group(const QString &title);
    void row(const QString &label, QWidget *control);
    void wide(QWidget *control);
    void finish();

    // Called whenever the model changes but the selection's shape doesn't.
    void onRefresh(std::function<void()> f) { m_refreshers.push_back(std::move(f)); }
    void refresh();

private:
    QVBoxLayout *m_layout;
    QGridLayout *m_grid = nullptr;
    int m_row = 0;
    bool m_first = true;
    QList<std::function<void()>> m_refreshers;
};

// A collapsible section's heading: a chevron and a bold title, flat until it's pointed at.
// Checked means open. A checked QToolButton would draw as pressed in, which reads as a button
// left on rather than as a heading.
class DisclosureHeader : public QToolButton
{
    Q_OBJECT
public:
    explicit DisclosureHeader(const QString &title, QWidget *parent = nullptr);
    QSize sizeHint() const override;
    QSize minimumSizeHint() const override { return sizeHint(); }

protected:
    void paintEvent(QPaintEvent *e) override;
};

// Keeps the wheel for scrolling the page: a field under `root` takes it only while it has the
// keyboard. Otherwise scrolling past a spin box, popup, or slider would quietly edit the chart.
void guardWheel(QWidget *root);

// A colour swatch that opens the colour dialog.
class ColorWell : public QToolButton
{
    Q_OBJECT
public:
    explicit ColorWell(QWidget *parent = nullptr);
    void setColor(const QColor &c);
    QColor color() const { return m_color; }

signals:
    void colorPicked(const QColor &c);

protected:
    void paintEvent(QPaintEvent *e) override;

private:
    QColor m_color = Qt::white;
};

// Keynote's Shape Styles grid, as the chart theme's palette. Picking a swatch names the slot
// rather than the colour, so the object follows the theme when it changes. Beneath it, whether
// the selection follows its theme, and a way back to it.
class SwatchGrid : public QWidget
{
    Q_OBJECT
public:
    explicit SwatchGrid(QWidget *parent = nullptr);
    // `current` is the selection's shared reference and colour, or none when it's mixed.
    // `ruleCaption` says why, when a colour rule decides the colour ("Coloured by status").
    void setTheme(const ChartTheme &theme, std::optional<std::pair<ThemeColor, QColor>> current,
                  const QString &ruleCaption = {});

signals:
    void picked(const ThemeColor &ref);

private:
    QVector<QToolButton *> m_swatches;
    QLabel *m_caption;
    QToolButton *m_reset;
};

// Slider paired with a numeric field; typing an exact value is always possible.
class SliderField : public QWidget
{
    Q_OBJECT
public:
    SliderField(double min, double max, int decimals, const QString &suffix, QWidget *parent = nullptr);
    void setValue(double v);
    double value() const;

signals:
    void edited(double v);

private:
    QSlider *m_slider;
    QDoubleSpinBox *m_spin;
    double m_scale;
};

// Plain-text field that reports its value when editing finishes (focus leaves).
class CommitTextEdit : public QPlainTextEdit
{
    Q_OBJECT
public:
    explicit CommitTextEdit(QWidget *parent = nullptr);
    void setTextIfIdle(const QString &s);

signals:
    void committed(const QString &text);

protected:
    void focusOutEvent(QFocusEvent *e) override;
};

// Two controls side by side with small captions beneath (e.g. Width / Height).
QWidget *captionedPair(QWidget *a, const QString &captionA, QWidget *b, const QString &captionB);
QToolButton *toolButton(const QIcon &icon, const QString &tip, bool checkable = false);
