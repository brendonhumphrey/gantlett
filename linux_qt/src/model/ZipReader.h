#pragma once

#include <QByteArray>
#include <QHash>
#include <QString>
#include <optional>

// The files inside a zip archive, read one at a time and never more than allowed: an archive is
// somebody else's, and a few kilobytes of one can claim to hold gigabytes. (PptxPackage::zip
// writes them.)
class ZipReader
{
public:
    enum class Problem { None, Damaged, Encrypted, TooLarge };

    // Reads the archive's directory. `limit` is the most that may be unpacked from it, in bytes,
    // over every file read.
    ZipReader(const QByteArray &archive, qint64 limit);
    Problem problem() const { return m_problem; }

    // One file, or nothing if there's none by that name (in any case, as Office has it), or it
    // can't be read, which `problem` then says.
    std::optional<QByteArray> file(const QString &path);

    // Unpacks a raw deflate stream (RFC 1951), stopping once it passes `size` bytes; nothing if
    // it's damaged. Qt's qUncompress can't be used: it wants zlib's wrapping and checksum, and
    // unpacks however much there turns out to be.
    static std::optional<QByteArray> inflate(QByteArrayView packed, qint64 size);

private:
    struct Entry {
        int method = 0;
        quint32 crc = 0;
        qint64 packedSize = 0, size = 0, offset = 0;
    };
    // The little-endian number in `bytes` bytes, or nothing past the end.
    std::optional<qint64> number(qint64 at, int bytes) const;

    QByteArray m_data;
    QHash<QString, Entry> m_entries;
    qint64 m_allowance;
    Problem m_problem = Problem::None;
};
