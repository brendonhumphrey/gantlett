#include "PptxPackage.h"

#include <array>

namespace {

const QString kHeader = QStringLiteral("<?xml version=\"1.0\" encoding=\"UTF-8\" standalone=\"yes\"?>\n");
const QString kOffice = QStringLiteral("http://schemas.openxmlformats.org/officeDocument/2006/relationships");
const QString kNamespaces = QStringLiteral("xmlns:a=\"http://schemas.openxmlformats.org/drawingml/2006/main\" "
                                           "xmlns:r=\"http://schemas.openxmlformats.org/officeDocument/2006/relationships\" "
                                           "xmlns:p=\"http://schemas.openxmlformats.org/presentationml/2006/main\"");
const QString kEmptyTree =
    QStringLiteral("<p:nvGrpSpPr><p:cNvPr id=\"1\" name=\"\"/><p:cNvGrpSpPr/><p:nvPr/></p:nvGrpSpPr>"
                   "<p:grpSpPr><a:xfrm><a:off x=\"0\" y=\"0\"/><a:ext cx=\"0\" cy=\"0\"/><a:chOff x=\"0\" y=\"0\"/>"
                   "<a:chExt cx=\"0\" cy=\"0\"/></a:xfrm></p:grpSpPr>");

QString relationships(const QVector<QPair<QString, QString>> &targets)
{
    QString xml = kHeader + QStringLiteral("<Relationships xmlns=\"http://schemas.openxmlformats.org/package/2006/relationships\">");
    int n = 0;
    for (const auto &[type, target] : targets)
        xml += QStringLiteral("<Relationship Id=\"rId%1\" Type=\"%2\" Target=\"%3\"/>").arg(++n).arg(type, target);
    return xml + QStringLiteral("</Relationships>");
}

QString contentTypes()
{
    const QString ml = QStringLiteral("application/vnd.openxmlformats-officedocument.presentationml.");
    const QVector<QPair<QString, QString>> overrides{
        {QStringLiteral("/ppt/presentation.xml"), ml + QStringLiteral("presentation.main+xml")},
        {QStringLiteral("/ppt/slideMasters/slideMaster1.xml"), ml + QStringLiteral("slideMaster+xml")},
        {QStringLiteral("/ppt/slideLayouts/slideLayout1.xml"), ml + QStringLiteral("slideLayout+xml")},
        {QStringLiteral("/ppt/slides/slide1.xml"), ml + QStringLiteral("slide+xml")},
        {QStringLiteral("/ppt/theme/theme1.xml"), QStringLiteral("application/vnd.openxmlformats-officedocument.theme+xml")},
        {QStringLiteral("/docProps/core.xml"), QStringLiteral("application/vnd.openxmlformats-package.core-properties+xml")},
        {QStringLiteral("/docProps/app.xml"), QStringLiteral("application/vnd.openxmlformats-officedocument.extended-properties+xml")},
    };
    QString xml = kHeader
        + QStringLiteral("<Types xmlns=\"http://schemas.openxmlformats.org/package/2006/content-types\">"
                         "<Default Extension=\"rels\" ContentType=\"application/vnd.openxmlformats-package.relationships+xml\"/>"
                         "<Default Extension=\"xml\" ContentType=\"application/xml\"/>");
    for (const auto &[part, type] : overrides)
        xml += QStringLiteral("<Override PartName=\"%1\" ContentType=\"%2\"/>").arg(part, type);
    return xml + QStringLiteral("</Types>");
}

// The title placeholder a slide's title is one of, so it shows in PowerPoint's outline.
QString titlePlaceholder(int width, int height)
{
    const int inset = width / 24;
    return QStringLiteral("<p:sp><p:nvSpPr><p:cNvPr id=\"2\" name=\"Title\"/><p:cNvSpPr><a:spLocks noGrp=\"1\"/></p:cNvSpPr>"
                          "<p:nvPr><p:ph type=\"title\"/></p:nvPr></p:nvSpPr>")
        + QStringLiteral("<p:spPr><a:xfrm><a:off x=\"%1\" y=\"%2\"/><a:ext cx=\"%3\" cy=\"%4\"/></a:xfrm>"
                         "<a:prstGeom prst=\"rect\"><a:avLst/></a:prstGeom></p:spPr>")
              .arg(inset).arg(height / 24).arg(width - 2 * inset).arg(height / 8)
        + QStringLiteral("<p:txBody><a:bodyPr anchor=\"ctr\"/><a:lstStyle/><a:p><a:r><a:rPr/><a:t>Title</a:t></a:r></a:p></p:txBody></p:sp>");
}

QString master(int width, int height)
{
    const QString level = QStringLiteral("<a:solidFill><a:schemeClr val=\"tx1\"/></a:solidFill><a:latin typeface=\"+mn-lt\"/>"
                                         "<a:ea typeface=\"+mn-ea\"/><a:cs typeface=\"+mn-cs\"/>");
    return kHeader + QStringLiteral("<p:sldMaster ") + kNamespaces
        + QStringLiteral("><p:cSld><p:bg><p:bgPr><a:solidFill><a:schemeClr val=\"bg1\"/></a:solidFill><a:effectLst/></p:bgPr></p:bg><p:spTree>")
        + kEmptyTree + titlePlaceholder(width, height)
        + QStringLiteral("</p:spTree></p:cSld><p:clrMap bg1=\"lt1\" tx1=\"dk1\" bg2=\"lt2\" tx2=\"dk2\" accent1=\"accent1\" accent2=\"accent2\" "
                         "accent3=\"accent3\" accent4=\"accent4\" accent5=\"accent5\" accent6=\"accent6\" hlink=\"hlink\" folHlink=\"folHlink\"/>"
                         "<p:sldLayoutIdLst><p:sldLayoutId id=\"2147483649\" r:id=\"rId1\"/></p:sldLayoutIdLst><p:txStyles>")
        + QStringLiteral("<p:titleStyle><a:lvl1pPr algn=\"l\"><a:defRPr sz=\"2800\" b=\"1\">") + level
        + QStringLiteral("</a:defRPr></a:lvl1pPr></p:titleStyle><p:bodyStyle><a:lvl1pPr><a:defRPr sz=\"1800\">") + level
        + QStringLiteral("</a:defRPr></a:lvl1pPr></p:bodyStyle><p:otherStyle><a:lvl1pPr><a:defRPr sz=\"1800\">") + level
        + QStringLiteral("</a:defRPr></a:lvl1pPr></p:otherStyle></p:txStyles></p:sldMaster>");
}

QString layout(int width, int height)
{
    return kHeader + QStringLiteral("<p:sldLayout ") + kNamespaces
        + QStringLiteral(" type=\"titleOnly\" preserve=\"1\"><p:cSld name=\"Title Only\"><p:spTree>") + kEmptyTree
        + titlePlaceholder(width, height)
        + QStringLiteral("</p:spTree></p:cSld><p:clrMapOvr><a:masterClrMapping/></p:clrMapOvr></p:sldLayout>");
}

QString themePart(const PptxPackage::Theme &theme)
{
    auto colour = [](const QString &name, const QString &hex) {
        return QStringLiteral("<a:%1><a:srgbClr val=\"%2\"/></a:%1>").arg(name, hex);
    };
    const QString placeholder = QStringLiteral("<a:solidFill><a:schemeClr val=\"phClr\"/></a:solidFill>");
    const QString name = PptxPackage::escape(theme.name);
    const QString font = QStringLiteral("<a:latin typeface=\"") + PptxPackage::escape(theme.font)
        + QStringLiteral("\"/><a:ea typeface=\"\"/><a:cs typeface=\"\"/>");
    QString accents, lines;
    for (int i = 0; i < theme.accents.size(); ++i)
        accents += colour(QStringLiteral("accent%1").arg(i + 1), theme.accents[i]);
    for (int width : {6350, 12700, 19050})
        lines += QStringLiteral("<a:ln w=\"%1\">").arg(width) + placeholder + QStringLiteral("</a:ln>");
    return kHeader + QStringLiteral("<a:theme xmlns:a=\"http://schemas.openxmlformats.org/drawingml/2006/main\" name=\"") + name
        + QStringLiteral("\"><a:themeElements><a:clrScheme name=\"") + name + QStringLiteral("\">") + colour(QStringLiteral("dk1"), theme.ink)
        + colour(QStringLiteral("lt1"), theme.page) + colour(QStringLiteral("dk2"), theme.secondInk)
        + colour(QStringLiteral("lt2"), theme.secondPage) + accents + colour(QStringLiteral("hlink"), theme.accents[0])
        + colour(QStringLiteral("folHlink"), theme.accents[4]) + QStringLiteral("</a:clrScheme><a:fontScheme name=\"") + name
        + QStringLiteral("\"><a:majorFont>") + font + QStringLiteral("</a:majorFont><a:minorFont>") + font
        + QStringLiteral("</a:minorFont></a:fontScheme><a:fmtScheme name=\"Plain\"><a:fillStyleLst>") + placeholder.repeated(3)
        + QStringLiteral("</a:fillStyleLst><a:lnStyleLst>") + lines + QStringLiteral("</a:lnStyleLst><a:effectStyleLst>")
        + QStringLiteral("<a:effectStyle><a:effectLst/></a:effectStyle>").repeated(3) + QStringLiteral("</a:effectStyleLst><a:bgFillStyleLst>")
        + placeholder.repeated(3) + QStringLiteral("</a:bgFillStyleLst></a:fmtScheme></a:themeElements></a:theme>");
}

} // namespace

QVector<PptxPackage::Part> PptxPackage::parts() const
{
    const int width = qRound(size.width() * kUnitsPerPoint), height = qRound(size.height() * kUnitsPerPoint);
    const QString presentation = kHeader + QStringLiteral("<p:presentation ") + kNamespaces
        + QStringLiteral("><p:sldMasterIdLst><p:sldMasterId id=\"2147483648\" r:id=\"rId1\"/></p:sldMasterIdLst><p:sldIdLst>"
                         "<p:sldId id=\"256\" r:id=\"rId2\"/></p:sldIdLst><p:sldSz cx=\"%1\" cy=\"%2\"/>"
                         "<p:notesSz cx=\"6858000\" cy=\"9144000\"/></p:presentation>").arg(width).arg(height);
    // Joined rather than filled in with arg(), since a title or a label may hold a "%1" itself.
    const QString slide = kHeader + QStringLiteral("<p:sld ") + kNamespaces + QStringLiteral("><p:cSld name=\"") + escape(title)
        + QStringLiteral("\"><p:spTree>") + kEmptyTree + shapes
        + QStringLiteral("</p:spTree></p:cSld><p:clrMapOvr><a:masterClrMapping/></p:clrMapOvr></p:sld>");
    const QString core = kHeader
        + QStringLiteral("<cp:coreProperties xmlns:cp=\"http://schemas.openxmlformats.org/package/2006/metadata/core-properties\" "
                         "xmlns:dc=\"http://purl.org/dc/elements/1.1/\"><dc:title>")
        + escape(title) + QStringLiteral("</dc:title></cp:coreProperties>");
    return {
        {QStringLiteral("[Content_Types].xml"), contentTypes()},
        {QStringLiteral("_rels/.rels"),
         relationships({{kOffice + QStringLiteral("/officeDocument"), QStringLiteral("ppt/presentation.xml")},
                        {QStringLiteral("http://schemas.openxmlformats.org/package/2006/relationships/metadata/core-properties"),
                         QStringLiteral("docProps/core.xml")},
                        {kOffice + QStringLiteral("/extended-properties"), QStringLiteral("docProps/app.xml")}})},
        {QStringLiteral("docProps/core.xml"), core},
        {QStringLiteral("docProps/app.xml"),
         kHeader + QStringLiteral("<Properties xmlns=\"http://schemas.openxmlformats.org/officeDocument/2006/extended-properties\">"
                                  "<Application>Gantlett</Application><Slides>1</Slides></Properties>")},
        {QStringLiteral("ppt/presentation.xml"), presentation},
        {QStringLiteral("ppt/_rels/presentation.xml.rels"),
         relationships({{kOffice + QStringLiteral("/slideMaster"), QStringLiteral("slideMasters/slideMaster1.xml")},
                        {kOffice + QStringLiteral("/slide"), QStringLiteral("slides/slide1.xml")},
                        {kOffice + QStringLiteral("/theme"), QStringLiteral("theme/theme1.xml")}})},
        {QStringLiteral("ppt/theme/theme1.xml"), themePart(theme)},
        {QStringLiteral("ppt/slideMasters/slideMaster1.xml"), master(width, height)},
        {QStringLiteral("ppt/slideMasters/_rels/slideMaster1.xml.rels"),
         relationships({{kOffice + QStringLiteral("/slideLayout"), QStringLiteral("../slideLayouts/slideLayout1.xml")},
                        {kOffice + QStringLiteral("/theme"), QStringLiteral("../theme/theme1.xml")}})},
        {QStringLiteral("ppt/slideLayouts/slideLayout1.xml"), layout(width, height)},
        {QStringLiteral("ppt/slideLayouts/_rels/slideLayout1.xml.rels"),
         relationships({{kOffice + QStringLiteral("/slideMaster"), QStringLiteral("../slideMasters/slideMaster1.xml")}})},
        {QStringLiteral("ppt/slides/slide1.xml"), slide},
        {QStringLiteral("ppt/slides/_rels/slide1.xml.rels"),
         relationships({{kOffice + QStringLiteral("/slideLayout"), QStringLiteral("../slideLayouts/slideLayout1.xml")}})},
    };
}

QByteArray PptxPackage::data() const
{
    QVector<QPair<QString, QByteArray>> files;
    for (const Part &part : parts())
        files.push_back({part.path, part.content.toUtf8()});
    return zip(files);
}

QString PptxPackage::escape(const QString &text)
{
    QString out;
    out.reserve(text.size());
    for (qsizetype i = 0; i < text.size(); ++i) {
        const QChar c = text[i];
        const ushort u = c.unicode();
        if (c.isSurrogate()) {
            // A whole pair, or nothing: half of one isn't a character.
            if (c.isHighSurrogate() && i + 1 < text.size() && text[i + 1].isLowSurrogate()) {
                out += c;
                out += text[++i];
            }
        } else if (c == QLatin1Char('&')) {
            out += QLatin1String("&amp;");
        } else if (c == QLatin1Char('<')) {
            out += QLatin1String("&lt;");
        } else if (c == QLatin1Char('>')) {
            out += QLatin1String("&gt;");
        } else if (c == QLatin1Char('"')) {
            out += QLatin1String("&quot;");
        } else if ((u >= 0x20 || c == QLatin1Char('\t') || c == QLatin1Char('\n')) && u != 0xFFFE && u != 0xFFFF) {
            out += c;
        }
    }
    return out;
}

QByteArray PptxPackage::zip(const QVector<QPair<QString, QByteArray>> &files)
{
    QByteArray archive, directory;
    auto append = [](quint32 value, int bytes, QByteArray &to) {
        for (int i = 0; i < bytes; ++i)
            to.append(char((value >> (8 * i)) & 0xFF));
    };
    for (const auto &[path, data] : files) {
        // qCompress puts four bytes of length before a zlib stream, whose own header is two and
        // checksum four: a zip wants only what's between.
        const QByteArray wrapped = qCompress(data);
        const QByteArray deflated = wrapped.mid(6, wrapped.size() - 10);
        const bool packs = wrapped.size() > 10 && deflated.size() < data.size();
        const QByteArray body = packs ? deflated : data;
        const QByteArray name = path.toUtf8();
        const quint32 offset = quint32(archive.size());
        QByteArray common; // what the local header and the directory's entry have in common
        append(20, 2, common);     // version needed
        append(0x0800, 2, common); // UTF-8 names
        append(packs ? 8 : 0, 2, common); // deflated or stored
        append(0, 2, common);      // time
        append(0x21, 2, common);   // 1 January 1980
        append(crc32(data), 4, common);
        append(quint32(body.size()), 4, common);
        append(quint32(data.size()), 4, common);
        append(quint32(name.size()), 2, common);
        append(0, 2, common);      // no extra field

        append(0x04034B50, 4, archive);
        archive += common + name + body;

        append(0x02014B50, 4, directory);
        append(20, 2, directory);  // version made by
        directory += common;
        append(0, 2, directory);   // no comment
        append(0, 2, directory);   // disk
        append(0, 2, directory);   // attributes
        append(0, 4, directory);
        append(offset, 4, directory);
        directory += name;
    }
    const quint32 start = quint32(archive.size());
    archive += directory;
    append(0x06054B50, 4, archive);
    append(0, 4, archive);         // disks
    append(quint32(files.size()), 2, archive);
    append(quint32(files.size()), 2, archive);
    append(quint32(directory.size()), 4, archive);
    append(start, 4, archive);
    append(0, 2, archive);
    return archive;
}

quint32 PptxPackage::crc32(const QByteArray &data)
{
    static const std::array<quint32, 256> table = [] {
        std::array<quint32, 256> t{};
        for (quint32 i = 0; i < 256; ++i) {
            quint32 value = i;
            for (int bit = 0; bit < 8; ++bit)
                value = value & 1 ? 0xEDB88320u ^ (value >> 1) : value >> 1;
            t[i] = value;
        }
        return t;
    }();
    quint32 crc = ~0u;
    for (const char byte : data)
        crc = table[(crc ^ quint8(byte)) & 0xFF] ^ (crc >> 8);
    return ~crc;
}
