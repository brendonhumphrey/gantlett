#include "InspectorWidgets.h"

#include <QAbstractSpinBox>
#include <QColorDialog>
#include <QComboBox>
#include <QDoubleSpinBox>
#include <QFrame>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QLabel>
#include <QPainter>
#include <QSignalBlocker>
#include <QSlider>
#include <QStyleOption>
#include <QVBoxLayout>
#include <QWheelEvent>
#include <cmath>

// ---------------------------------------------------------------------------------------

FormPage::FormPage(QWidget *parent) : QWidget(parent), m_layout(new QVBoxLayout(this))
{
    m_layout->setContentsMargins(0, 4, 0, 8);
    m_layout->setSpacing(0);
}

void FormPage::group(const QString &title)
{
    if (!m_first) {
        auto *line = new QFrame(this);
        line->setFrameShape(QFrame::HLine);
        line->setFrameShadow(QFrame::Plain);
        line->setStyleSheet(QStringLiteral("color: palette(midlight);"));
        auto *wrap = new QHBoxLayout;
        wrap->setContentsMargins(12, 8, 12, 4);
        wrap->addWidget(line);
        m_layout->addLayout(wrap);
    }
    m_first = false;
    if (!title.isEmpty()) {
        auto *label = new QLabel(title, this);
        QFont f = label->font();
        f.setBold(true);
        f.setPointSizeF(f.pointSizeF() * 0.92);
        label->setFont(f);
        label->setContentsMargins(12, 4, 12, 2);
        m_layout->addWidget(label);
    }
    m_grid = new QGridLayout;
    m_grid->setContentsMargins(12, 2, 12, 2);
    m_grid->setHorizontalSpacing(8);
    m_grid->setVerticalSpacing(4);
    m_grid->setColumnStretch(1, 1);
    // One label width for every group, so the controls line up down the whole page.
    m_grid->setColumnMinimumWidth(0, fontMetrics().horizontalAdvance(QStringLiteral("Duration")) + 2);
    m_layout->addLayout(m_grid);
    m_row = 0;
}

void FormPage::row(const QString &label, QWidget *control)
{
    if (!m_grid)
        group(QString());
    auto *l = new QLabel(label, this);
    l->setAlignment(Qt::AlignLeft | Qt::AlignVCenter);
    m_grid->addWidget(l, m_row, 0);
    m_grid->addWidget(control, m_row, 1);
    ++m_row;
}

void FormPage::wide(QWidget *control)
{
    if (!m_grid)
        group(QString());
    m_grid->addWidget(control, m_row, 0, 1, 2);
    ++m_row;
}

void FormPage::finish() { m_layout->addStretch(1); }

void FormPage::refresh()
{
    for (const auto &f : m_refreshers)
        f();
}

// ---------------------------------------------------------------------------------------

DisclosureHeader::DisclosureHeader(const QString &title, QWidget *parent) : QToolButton(parent)
{
    setText(title);
    setCheckable(true);
    setAutoRaise(true);
    setCursor(Qt::PointingHandCursor);
    QFont f = font();
    f.setBold(true);
    setFont(f);
}

QSize DisclosureHeader::sizeHint() const
{
    const QFontMetrics fm(font());
    return {fm.horizontalAdvance(text()) + 34, fm.height() + 10};
}

void DisclosureHeader::paintEvent(QPaintEvent *)
{
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);
    const QColor ink = palette().color(QPalette::WindowText);
    if (underMouse() || hasFocus()) {
        QColor wash = ink;
        wash.setAlphaF(isDown() ? 0.14f : 0.07f);
        p.setPen(Qt::NoPen);
        p.setBrush(wash);
        p.drawRoundedRect(QRectF(rect()).adjusted(1, 1, -1, -1), 5, 5);
    }
    QColor quiet = ink;
    quiet.setAlphaF(0.6f);
    p.setPen(QPen(quiet, 1.5, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
    const QPointF c(13, height() / 2.0);
    if (isChecked())
        p.drawPolyline(QPolygonF{c + QPointF(-4, -2), c + QPointF(0, 2), c + QPointF(4, -2)});
    else
        p.drawPolyline(QPolygonF{c + QPointF(-2, -4), c + QPointF(2, 0), c + QPointF(-2, 4)});
    p.setPen(ink);
    p.drawText(rect().adjusted(24, 0, -4, 0), Qt::AlignLeft | Qt::AlignVCenter, text());
}

// ---------------------------------------------------------------------------------------

namespace {

class WheelGuard : public QObject
{
public:
    using QObject::QObject;

    bool eventFilter(QObject *watched, QEvent *event) override
    {
        if (event->type() != QEvent::Wheel || static_cast<QWidget *>(watched)->hasFocus())
            return false;
        event->ignore(); // so it goes on to the scroll area behind
        return true;
    }
};

} // namespace

void guardWheel(QWidget *root)
{
    auto *guard = new WheelGuard(root);
    for (QWidget *w : root->findChildren<QWidget *>()) {
        if (!qobject_cast<QAbstractSpinBox *>(w) && !qobject_cast<QComboBox *>(w) && !qobject_cast<QAbstractSlider *>(w))
            continue;
        if (w->focusPolicy() == Qt::WheelFocus)
            w->setFocusPolicy(Qt::StrongFocus); // the wheel alone doesn't give it the keyboard
        w->installEventFilter(guard);
    }
}

// ---------------------------------------------------------------------------------------

ColorWell::ColorWell(QWidget *parent) : QToolButton(parent)
{
    setMinimumSize(48, 22);
    setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
    setToolTip(QStringLiteral("Choose a colour"));
    connect(this, &QToolButton::clicked, this, [this] {
        const QColor c = QColorDialog::getColor(m_color, this, QStringLiteral("Colour"));
        if (c.isValid()) {
            setColor(c);
            emit colorPicked(c);
        }
    });
}

void ColorWell::setColor(const QColor &c)
{
    m_color = c;
    update();
}

void ColorWell::paintEvent(QPaintEvent *)
{
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);
    const QRectF r = QRectF(rect()).adjusted(1.5, 1.5, -1.5, -1.5);
    p.setPen(QPen(palette().color(QPalette::Mid), 1));
    p.setBrush(palette().color(QPalette::Button));
    p.drawRoundedRect(r, 4, 4);
    p.setPen(Qt::NoPen);
    p.setBrush(m_color);
    p.drawRoundedRect(r.adjusted(3, 3, -3, -3), 2.5, 2.5);
}

// ---------------------------------------------------------------------------------------

SwatchGrid::SwatchGrid(QWidget *parent) : QWidget(parent), m_caption(new QLabel(this)), m_reset(new QToolButton(this))
{
    auto *outer = new QVBoxLayout(this);
    outer->setContentsMargins(0, 0, 0, 0);
    outer->setSpacing(5);
    auto *grid = new QGridLayout;
    grid->setSpacing(5);
    outer->addLayout(grid);
    for (int slot = 0; slot < ChartTheme::kPaletteSize; ++slot) {
        auto *b = new QToolButton(this);
        b->setFixedSize(40, 22);
        b->setText(QStringLiteral("Text"));
        b->setToolTip(QStringLiteral("Palette colour %1").arg(slot + 1));
        connect(b, &QToolButton::clicked, this, [this, slot] { emit picked(ThemeColor::palette(slot)); });
        grid->addWidget(b, slot / 4, slot % 4);
        m_swatches.push_back(b);
    }
    auto *row = new QHBoxLayout;
    m_caption->setForegroundRole(QPalette::PlaceholderText);
    row->addWidget(m_caption, 1);
    m_reset->setText(QStringLiteral("Reset to Theme"));
    connect(m_reset, &QToolButton::clicked, this, [this] { emit picked(ThemeColor::kindDefault()); });
    row->addWidget(m_reset);
    outer->addLayout(row);
    setTheme(ChartTheme::classic(), std::nullopt);
}

void SwatchGrid::setTheme(const ChartTheme &theme, std::optional<std::pair<ThemeColor, QColor>> current,
                          const QString &ruleCaption)
{
    for (int slot = 0; slot < m_swatches.size(); ++slot) {
        const QColor c = theme.palette.value(slot);
        // A custom colour that happens to equal a swatch shows it too.
        const bool isCurrent = current
            && ((current->first.source == ThemeColor::Source::Palette && current->first.slot == slot)
                || (current->first.isCustom() && Themes::matchesRgb(c, current->second, 0.02)));
        m_swatches[slot]->setStyleSheet(
            QStringLiteral("QToolButton { background: %1; color: %2; border: %3; border-radius: 4px; font-size: 9px; font-weight: 600; }"
                           "QToolButton:hover { border: 2px solid #2F7CF6; }")
                .arg(c.name(), Themes::contrastingLabel(c).name(),
                     isCurrent ? QStringLiteral("2px solid #2F7CF6") : QStringLiteral("1px solid %1").arg(c.darker(130).name())));
    }
    if (!ruleCaption.isEmpty())
        m_caption->setText(ruleCaption);
    else if (!current)
        m_caption->setText(QStringLiteral("Mixed"));
    else if (current->first.source == ThemeColor::Source::KindDefault)
        m_caption->setText(QStringLiteral("Theme default"));
    else if (current->first.source == ThemeColor::Source::Palette)
        m_caption->setText(QStringLiteral("Palette colour %1").arg(current->first.slot + 1));
    else
        m_caption->setText(QStringLiteral("Custom"));
    m_reset->setEnabled(!current || current->first.source != ThemeColor::Source::KindDefault);
}

// ---------------------------------------------------------------------------------------

SliderField::SliderField(double min, double max, int decimals, const QString &suffix, QWidget *parent)
    : QWidget(parent), m_slider(new QSlider(Qt::Horizontal, this)), m_spin(new QDoubleSpinBox(this)),
      m_scale(std::pow(10.0, decimals))
{
    auto *l = new QHBoxLayout(this);
    l->setContentsMargins(0, 0, 0, 0);
    l->setSpacing(6);
    m_slider->setRange(int(std::lround(min * m_scale)), int(std::lround(max * m_scale)));
    m_spin->setRange(min, max);
    m_spin->setDecimals(decimals);
    m_spin->setSuffix(suffix);
    m_spin->setKeyboardTracking(false);
    m_spin->setFixedWidth(72);
    l->addWidget(m_slider, 1);
    l->addWidget(m_spin);
    connect(m_slider, &QSlider::valueChanged, this, [this](int v) {
        const QSignalBlocker b(m_spin);
        m_spin->setValue(v / m_scale);
        emit edited(v / m_scale);
    });
    connect(m_spin, &QDoubleSpinBox::valueChanged, this, [this](double v) {
        const QSignalBlocker b(m_slider);
        m_slider->setValue(int(std::lround(v * m_scale)));
        emit edited(v);
    });
}

void SliderField::setValue(double v)
{
    const QSignalBlocker a(m_slider), b(m_spin);
    m_slider->setValue(int(std::lround(v * m_scale)));
    m_spin->setValue(v);
}

double SliderField::value() const { return m_spin->value(); }

// ---------------------------------------------------------------------------------------

CommitTextEdit::CommitTextEdit(QWidget *parent) : QPlainTextEdit(parent)
{
    setTabChangesFocus(true);
    setFixedHeight(64);
}

void CommitTextEdit::setTextIfIdle(const QString &s)
{
    if (hasFocus() || toPlainText() == s)
        return;
    const QSignalBlocker b(this);
    setPlainText(s);
}

void CommitTextEdit::focusOutEvent(QFocusEvent *e)
{
    QPlainTextEdit::focusOutEvent(e);
    emit committed(toPlainText());
}

// ---------------------------------------------------------------------------------------

QWidget *captionedPair(QWidget *a, const QString &captionA, QWidget *b, const QString &captionB)
{
    auto *w = new QWidget;
    auto *g = new QGridLayout(w);
    g->setContentsMargins(0, 0, 0, 0);
    g->setHorizontalSpacing(6);
    g->setVerticalSpacing(0);
    auto caption = [](const QString &s) {
        auto *l = new QLabel(s);
        QFont f = l->font();
        f.setPointSizeF(f.pointSizeF() * 0.82);
        l->setFont(f);
        l->setAlignment(Qt::AlignHCenter);
        l->setForegroundRole(QPalette::PlaceholderText);
        return l;
    };
    int col = 0;
    for (auto [widget, text] : {std::pair{a, captionA}, std::pair{b, captionB}}) {
        if (!widget)
            continue;
        g->addWidget(widget, 0, col);
        g->addWidget(caption(text), 1, col);
        ++col;
    }
    return w;
}

QToolButton *toolButton(const QIcon &icon, const QString &tip, bool checkable)
{
    auto *b = new QToolButton;
    b->setIcon(icon);
    b->setToolTip(tip);
    b->setCheckable(checkable);
    b->setAutoRaise(true);
    b->setIconSize(QSize(18, 18));
    return b;
}
