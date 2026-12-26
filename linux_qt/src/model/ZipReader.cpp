#include "ZipReader.h"

#include "render/PptxPackage.h"

#include <algorithm>
#include <array>
#include <vector>

ZipReader::ZipReader(const QByteArray &archive, qint64 limit) : m_data(archive), m_allowance(limit)
{
    m_problem = Problem::Damaged;
    // The end record is the last thing in it, before a comment of up to 65,535 bytes.
    qint64 end = m_data.size() - 22;
    const qint64 first = std::max<qint64>(0, end - 0xFFFF);
    while (end >= first && number(end, 4) != 0x06054B50)
        --end;
    if (end < first)
        return;
    const auto count = number(end + 10, 2), directory = number(end + 16, 4);
    if (!count || !directory)
        return;
    qint64 at = *directory;
    for (qint64 i = 0; i < *count; ++i) {
        if (number(at, 4) != 0x02014B50 || at + 46 > m_data.size())
            return;
        // All within the 46 bytes just checked.
        auto field = [&](int offset, int bytes) { return *number(at + offset, bytes); };
        const qint64 nameLength = field(28, 2);
        if (at + 46 + nameLength > m_data.size())
            return;
        if (field(8, 2) & 1) {
            m_problem = Problem::Encrypted;
            return;
        }
        const QString name = QString::fromUtf8(m_data.constData() + at + 46, nameLength).toLower();
        if (!m_entries.contains(name))
            m_entries.insert(name, {int(field(10, 2)), quint32(field(16, 4)), field(20, 4), field(24, 4), field(42, 4)});
        at += 46 + nameLength + field(30, 2) + field(32, 2);
    }
    m_problem = Problem::None;
}

std::optional<qint64> ZipReader::number(qint64 at, int bytes) const
{
    if (at < 0 || at + bytes > m_data.size())
        return std::nullopt;
    qint64 value = 0;
    for (int i = 0; i < bytes; ++i)
        value |= qint64(quint8(m_data[at + i])) << (8 * i);
    return value;
}

std::optional<QByteArray> ZipReader::file(const QString &path)
{
    const auto found = m_entries.constFind(path.toLower());
    if (m_problem != Problem::None || found == m_entries.cend())
        return std::nullopt;
    const Entry &e = *found;
    auto fail = [this](Problem p) {
        m_problem = p;
        return std::nullopt;
    };
    // Sizes past 4 GB, written as all ones, are past the limit anyway.
    if (e.size > m_allowance)
        return fail(Problem::TooLarge);
    const auto nameLength = number(e.offset + 26, 2), extra = number(e.offset + 28, 2);
    if (number(e.offset, 4) != 0x04034B50 || !nameLength || !extra)
        return fail(Problem::Damaged);
    const qint64 start = e.offset + 30 + *nameLength + *extra;
    if (start + e.packedSize > m_data.size())
        return fail(Problem::Damaged);
    const QByteArrayView packed = QByteArrayView(m_data).sliced(start, e.packedSize);
    std::optional<QByteArray> unpacked;
    if (e.method == 0)
        unpacked = packed.toByteArray();
    else if (e.method == 8)
        unpacked = inflate(packed, e.size);
    if (!unpacked || unpacked->size() != e.size || PptxPackage::crc32(*unpacked) != e.crc)
        return fail(Problem::Damaged);
    m_allowance -= unpacked->size();
    return unpacked;
}

namespace {

// Bits from the least significant of each byte. Past the end it gives zeros and says so.
struct Bits {
    QByteArrayView data;
    qsizetype at = 0;
    quint32 held = 0;
    int count = 0;
    bool isPastEnd = false;

    int take(int n)
    {
        while (count < n) {
            if (at < data.size())
                held |= quint32(quint8(data[at++])) << count;
            else
                isPastEnd = true;
            count += 8;
        }
        const int value = int(held & ((1u << n) - 1));
        held >>= n;
        count -= n;
        return value;
    }
};

constexpr int kLongestCode = 15;

// A set of Huffman codes, as how many there are of each length and their symbols in order.
struct Codes {
    std::array<int, kLongestCode + 1> counts{};
    std::vector<int> symbols;

    // False when the lengths ask for more codes than there are.
    bool set(const int *lengths, int n)
    {
        counts.fill(0);
        for (int i = 0; i < n; ++i)
            ++counts[size_t(lengths[i])];
        counts[0] = 0;
        std::array<int, kLongestCode + 2> offsets{};
        int left = 1;
        for (size_t length = 1; length <= kLongestCode; ++length) {
            left = 2 * left - counts[length];
            if (left < 0)
                return false;
            offsets[length + 1] = offsets[length] + counts[length];
        }
        symbols.assign(size_t(offsets[kLongestCode + 1]), 0);
        for (int i = 0; i < n; ++i)
            if (lengths[i])
                symbols[size_t(offsets[size_t(lengths[i])]++)] = i;
        return true;
    }

    // The next symbol, or -1 for a code that stands for none.
    int next(Bits &bits) const
    {
        int code = 0, first = 0, index = 0;
        for (size_t length = 1; length <= kLongestCode; ++length) {
            code |= bits.take(1);
            const int count = counts[length];
            if (code - first < count)
                return symbols[size_t(index + code - first)];
            index += count;
            first = (first + count) << 1;
            code <<= 1;
        }
        return -1;
    }
};

constexpr int kLengthBase[] = {3,  4,  5,  6,  7,  8,  9,  10, 11,  13,  15,  17,  19,  23, 27,
                               31, 35, 43, 51, 59, 67, 83, 99, 115, 131, 163, 195, 227, 258};
constexpr int kLengthBits[] = {0, 0, 0, 0, 0, 0, 0, 0, 1, 1, 1, 1, 2, 2, 2, 2, 3, 3, 3, 3, 4, 4, 4, 4, 5, 5, 5, 5, 0};
constexpr int kDistanceBase[] = {1,   2,   3,   4,   5,   7,    9,    13,   17,   25,   33,   49,   65,    97,    129,
                                 193, 257, 385, 513, 769, 1025, 1537, 2049, 3073, 4097, 6145, 8193, 12289, 16385, 24577};
constexpr int kDistanceBits[] = {0, 0, 0, 0, 1, 1, 2, 2, 3, 3, 4, 4, 5, 5, 6, 6, 7, 7, 8, 8, 9, 9, 10, 10, 11, 11, 12, 12, 13, 13};
constexpr int kEndOfBlock = 256;

// The codes a block of the "dynamic" kind begins by giving.
bool readCodes(Bits &bits, Codes &literals, Codes &distances)
{
    static constexpr int kOrder[] = {16, 17, 18, 0, 8, 7, 9, 6, 10, 5, 11, 4, 12, 3, 13, 2, 14, 1, 15};
    const int literalCount = bits.take(5) + 257, distanceCount = bits.take(5) + 1, lengthCount = bits.take(4) + 4;
    if (literalCount > 286 || distanceCount > 30)
        return false;
    std::array<int, 320> lengths{};
    for (int i = 0; i < lengthCount; ++i)
        lengths[size_t(kOrder[i])] = bits.take(3);
    Codes lengthCodes;
    if (!lengthCodes.set(lengths.data(), 19))
        return false;
    lengths.fill(0);
    const int total = literalCount + distanceCount;
    for (int i = 0; i < total;) {
        const int symbol = lengthCodes.next(bits);
        if (symbol < 0 || bits.isPastEnd)
            return false;
        if (symbol < 16) {
            lengths[size_t(i++)] = symbol;
            continue;
        }
        if (symbol == 16 && i == 0)
            return false;
        const int value = symbol == 16 ? lengths[size_t(i - 1)] : 0;
        const int repeat = symbol == 16 ? 3 + bits.take(2) : symbol == 17 ? 3 + bits.take(3) : 11 + bits.take(7);
        if (i + repeat > total)
            return false;
        for (int k = 0; k < repeat; ++k)
            lengths[size_t(i++)] = value;
    }
    return lengths[kEndOfBlock] != 0 && literals.set(lengths.data(), literalCount)
        && distances.set(lengths.data() + literalCount, distanceCount);
}

} // namespace

std::optional<QByteArray> ZipReader::inflate(QByteArrayView packed, qint64 size)
{
    Bits bits{packed};
    QByteArray out;
    bool isLast = false;
    while (!isLast && out.size() <= size) {
        isLast = bits.take(1);
        const int kind = bits.take(2);
        if (kind == 3 || bits.isPastEnd)
            return std::nullopt;
        if (kind == 0) {
            // Stored as it is, from the next whole byte. Never more than that byte is held.
            bits.held = 0;
            bits.count = 0;
            const int length = bits.take(16), check = bits.take(16);
            if (bits.isPastEnd || length != (~check & 0xFFFF) || bits.at + length > packed.size())
                return std::nullopt;
            out += packed.sliced(bits.at, length);
            bits.at += length;
            continue;
        }
        Codes literals, distances;
        if (kind == 1) {
            std::array<int, 288> lengths{};
            for (size_t i = 0; i < lengths.size(); ++i)
                lengths[i] = i < 144 ? 8 : i < 256 ? 9 : i < 280 ? 7 : 8;
            literals.set(lengths.data(), 288);
            lengths.fill(5);
            distances.set(lengths.data(), 30);
        } else if (!readCodes(bits, literals, distances)) {
            return std::nullopt;
        }
        while (out.size() <= size) {
            const int symbol = literals.next(bits);
            if (symbol < 0 || bits.isPastEnd)
                return std::nullopt;
            if (symbol == kEndOfBlock)
                break;
            if (symbol < kEndOfBlock) {
                out += char(symbol);
                continue;
            }
            const int l = symbol - 257;
            if (l >= int(std::size(kLengthBase)))
                return std::nullopt;
            const int length = kLengthBase[l] + bits.take(kLengthBits[l]);
            const int d = distances.next(bits);
            if (d < 0 || d >= int(std::size(kDistanceBase)))
                return std::nullopt;
            const int distance = kDistanceBase[d] + bits.take(kDistanceBits[d]);
            if (bits.isPastEnd || distance > out.size())
                return std::nullopt;
            // One at a time, since it may repeat what it's just written.
            for (int i = 0; i < length; ++i)
                out += out[out.size() - distance];
        }
    }
    return out;
}
