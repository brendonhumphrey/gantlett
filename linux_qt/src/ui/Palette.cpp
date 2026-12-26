#include "Palette.h"

#include "Icons.h"
#include "model/Swimlanes.h"

#include <QApplication>
#include <QDrag>
#include <QGridLayout>
#include <QMimeData>
#include <QMouseEvent>
#include <QResizeEvent>
#include <QToolButton>

namespace {

class PaletteButton : public QToolButton
{
public:
    // One for a kind, or for a swimlane, which isn't an object, with none.
    PaletteButton(std::optional<ItemKind> kind, Palette *palette) : QToolButton(palette), m_kind(kind), m_palette(palette)
    {
        setIcon(kind ? Icons::kind(*kind) : Icons::swimlane());
        setIconSize(QSize(28, 28));
        setText(kind ? Kinds::displayName(*kind) : Swimlane::defaultName());
        setToolButtonStyle(Qt::ToolButtonTextUnderIcon);
        setAutoRaise(true);
        setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
        setToolTip(kind ? QStringLiteral("Drag onto the chart, or double-click, to add a %1").arg(Kinds::displayName(*kind).toLower())
                        : QStringLiteral("Double-click to add a swimlane round the selected objects, or an empty one"));
        QFont f = font();
        f.setPointSizeF(f.pointSizeF() * 0.85);
        setFont(f);
    }

protected:
    void mousePressEvent(QMouseEvent *e) override
    {
        if (e->button() == Qt::LeftButton)
            m_press = e->position().toPoint();
        QToolButton::mousePressEvent(e);
    }

    void mouseMoveEvent(QMouseEvent *e) override
    {
        if (!m_kind || !(e->buttons() & Qt::LeftButton)
            || (e->position().toPoint() - m_press).manhattanLength() < QApplication::startDragDistance()) {
            QToolButton::mouseMoveEvent(e);
            return;
        }
        setDown(false);
        Palette::startDrag(this, Palette::kKindMime, Kinds::key(*m_kind).toUtf8(), icon().pixmap(iconSize()));
    }

    void mouseDoubleClickEvent(QMouseEvent *e) override
    {
        if (e->button() != Qt::LeftButton)
            return;
        if (m_kind)
            emit m_palette->kindActivated(*m_kind);
        else
            emit m_palette->swimlaneActivated();
    }

private:
    std::optional<ItemKind> m_kind;
    Palette *m_palette;
    QPoint m_press;
};

} // namespace

void Palette::startDrag(QWidget *source, const char *format, const QByteArray &value, const QPixmap &pixmap)
{
    auto *mime = new QMimeData;
    mime->setData(QString::fromLatin1(format), value);
    auto *drag = new QDrag(source);
    drag->setMimeData(mime);
    drag->setPixmap(pixmap);
    drag->setHotSpot(QRectF(QPointF(), pixmap.deviceIndependentSize()).center().toPoint());
    drag->exec(Qt::CopyAction, Qt::CopyAction);
}

Palette::Palette(QWidget *parent) : QWidget(parent), m_grid(new QGridLayout(this))
{
    m_grid->setContentsMargins(0, 0, 0, 0);
    m_grid->setSpacing(2);
    for (ItemKind kind : Kinds::all)
        m_buttons.push_back(new PaletteButton(kind, this));
    m_buttons.push_back(new PaletteButton(std::nullopt, this));
    layOut(2);
}

void Palette::setTheme(const ChartTheme &theme)
{
    if (theme == m_theme)
        return;
    m_theme = theme;
    for (int i = 0; i < m_buttons.size() - 1; ++i)
        m_buttons[i]->setIcon(Icons::kind(Kinds::all[i], theme));
    m_buttons.last()->setIcon(Icons::swimlane(theme));
}

void Palette::resizeEvent(QResizeEvent *e)
{
    QWidget::resizeEvent(e);
    layOut(columnCount(width(), m_columns));
}

void Palette::layOut(int columns)
{
    if (columns == m_columns)
        return;
    m_columns = columns;
    for (QToolButton *b : std::as_const(m_buttons))
        m_grid->removeWidget(b);
    for (int i = 0; i < m_buttons.size(); ++i)
        m_grid->addWidget(m_buttons[i], i / columns, i % columns);
}
