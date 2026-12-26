#pragma once

#include "model/Themes.h"
#include "model/Types.h"

#include <QList>
#include <QWidget>

class QGridLayout;
class QToolButton;

// The drag-and-drop object palette: one entry per primitive. Dragging an entry onto the
// canvas adds that kind; double-clicking adds it in the middle of the visible chart. Two
// columns, or three once the column is dragged wide enough to hold them (as on the Mac).
class Palette : public QWidget
{
    Q_OBJECT
public:
    static constexpr const char *kKindMime = "application/x-gantlett-kind";

    explicit Palette(QWidget *parent = nullptr);
    // Redraws the entries in `theme`'s colours, as a dropped item will take them.
    void setTheme(const ChartTheme &theme);

    // Three columns from 280 pixels, and back to two only below 260. The gap is wider than
    // a scroll bar, since fewer rows can hide the column's scroll bar and so widen the
    // palette, which could otherwise flip the count back and forth.
    static int columnCount(int width, int current) { return current == 3 ? (width < 260 ? 2 : 3) : (width >= 280 ? 3 : 2); }

    // Drags `value` from any of the palettes onto the canvas, returning once it's dropped.
    // Always offered as a copy: Wayland has no link action, and never delivers a drag that
    // offers only that.
    static void startDrag(QWidget *source, const char *format, const QByteArray &value, const QPixmap &pixmap);

signals:
    void kindActivated(ItemKind kind);
    // The Swimlane tile, the last. It's added by double-click alone: one goes round what's
    // selected or beneath everything, not where it's dropped.
    void swimlaneActivated();

protected:
    void resizeEvent(QResizeEvent *e) override;

private:
    void layOut(int columns);

    QGridLayout *m_grid;
    QList<QToolButton *> m_buttons;
    int m_columns = 0;
    ChartTheme m_theme = ChartTheme::classic();
};
