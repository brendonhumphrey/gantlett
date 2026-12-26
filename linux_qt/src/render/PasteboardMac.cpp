#include "PasteboardMac.h"

#include <QMimeData>
#include <QUtiMimeConverter>

namespace {

class DrawingConverter : public QUtiMimeConverter
{
public:
    QString mimeForUti(const QString &uti) const override
    {
        if (uti == QLatin1String("com.adobe.pdf"))
            return QStringLiteral("application/pdf");
        if (uti == QLatin1String("public.svg-image"))
            return QStringLiteral("image/svg+xml");
        return {};
    }
    QString utiForMime(const QString &mime) const override
    {
        if (mime == QLatin1String("application/pdf"))
            return QStringLiteral("com.adobe.pdf");
        if (mime == QLatin1String("image/svg+xml"))
            return QStringLiteral("public.svg-image");
        return {};
    }
    QVariant convertToMime(const QString &, const QList<QByteArray> &data, const QString &) const override
    {
        return data.isEmpty() ? QByteArray() : data.first();
    }
    QList<QByteArray> convertFromMime(const QString &, const QVariant &data, const QString &) const override
    {
        return {data.toByteArray()};
    }
};

} // namespace

void PasteboardMac::registerTypes()
{
    static const DrawingConverter converter; // which registers itself
}
