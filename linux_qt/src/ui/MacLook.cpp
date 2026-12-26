#include "MacLook.h"

#include <QApplication>
#include <QPainter>
#include <QProxyStyle>
#include <QStyleOptionToolButton>
#include <QToolBar>
#include <QToolButton>
#include <QTranslator>

namespace {

// Qt's Mac style draws a flat (auto-raise) button outside a toolbar with a full bezel, which
// boxes every object in the palette. These are plain until pointed at, as Keynote's are.
class Style : public QProxyStyle
{
public:
    using QProxyStyle::QProxyStyle;

    void drawComplexControl(ComplexControl control, const QStyleOptionComplex *option, QPainter *p, const QWidget *widget) const override
    {
        const auto *button = qobject_cast<const QToolButton *>(widget);
        const auto *o = qstyleoption_cast<const QStyleOptionToolButton *>(option);
        if (control != CC_ToolButton || !button || !o || !button->autoRaise() || qobject_cast<const QToolBar *>(button->parentWidget())) {
            QProxyStyle::drawComplexControl(control, option, p, widget);
            return;
        }
        const bool enabled = o->state & State_Enabled;
        const double strength = !enabled ? 0 : (o->state & (State_Sunken | State_On)) ? 0.16 : (o->state & State_MouseOver) ? 0.08 : 0;
        if (strength > 0) {
            QColor fill = o->palette.color(QPalette::WindowText);
            fill.setAlphaF(float(strength));
            p->save();
            p->setRenderHint(QPainter::Antialiasing);
            p->setPen(Qt::NoPen);
            p->setBrush(fill);
            p->drawRoundedRect(QRectF(o->rect).adjusted(1, 1, -1, -1), 6, 6);
            p->restore();
        }
        QStyleOptionToolButton label = *o;
        label.rect = o->rect.adjusted(2, 2, -2, -2);
        proxy()->drawControl(CE_ToolButtonLabel, &label, p, widget);
    }

    // Flat, with a line beneath, rather than the grey gradient of an older macOS.
    void drawControl(ControlElement element, const QStyleOption *option, QPainter *p, const QWidget *widget) const override
    {
        if (element != CE_ToolBar) {
            QProxyStyle::drawControl(element, option, p, widget);
            return;
        }
        p->fillRect(option->rect, option->palette.window());
        QColor line = option->palette.color(QPalette::WindowText);
        line.setAlphaF(0.15f);
        p->fillRect(QRect(option->rect.left(), option->rect.bottom(), option->rect.width(), 1), line);
    }
};

// Since macOS 13 the app menu says Settings, where Qt still says Preferences.
class Words : public QTranslator
{
public:
    using QTranslator::QTranslator;
    bool isEmpty() const override { return false; }
    QString translate(const char *context, const char *source, const char *, int) const override
    {
        if (qstrcmp(context, "MAC_APPLICATION_MENU") == 0 && QByteArrayView(source).startsWith("Preferences"))
            return QStringLiteral("Settings…");
        return {};
    }
};

} // namespace

void MacLook::apply(QApplication &app)
{
    QApplication::setStyle(new Style);
    QCoreApplication::installTranslator(new Words(&app));
}
