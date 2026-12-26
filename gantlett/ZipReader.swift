import Compression
import Foundation

/// The files inside a zip archive, read one at a time and never more than
/// allowed: an archive is somebody else's, and a few kilobytes of one can
/// claim to hold gigabytes. (`PPTXPackage.zip` writes them.)
nonisolated struct ZipReader {
    enum Problem: Error { case damaged, encrypted, tooLarge }

    private struct Entry {
        var method: Int, crc: UInt32, packedSize: Int, size: Int, offset: Int
    }

    private let data: Data
    private var entries: [String: Entry] = [:]
    /// How much more may be unpacked, over every file read.
    private var allowance: Int

    /// Reads the archive's directory. `limit` is the most that may be
    /// unpacked from it, in bytes.
    init(_ archive: Data, limit: Int) throws {
        data = Data(archive) // so its indices start at 0
        allowance = limit
        // The end record is the last thing in it, before a comment of up to
        // 65,535 bytes.
        guard data.count >= 22,
              let end = stride(from: data.count - 22, through: max(0, data.count - 22 - 0xFFFF), by: -1)
                .first(where: { number($0, 4) == 0x06054B50 }),
              let count = number(end + 10, 2), var at = number(end + 16, 4)
        else { throw Problem.damaged }
        for _ in 0..<count {
            guard number(at, 4) == 0x02014B50, let flags = number(at + 8, 2), let method = number(at + 10, 2),
                  let crc = number(at + 16, 4), let packedSize = number(at + 20, 4), let size = number(at + 24, 4),
                  let nameLength = number(at + 28, 2), let extra = number(at + 30, 2), let comment = number(at + 32, 2),
                  let offset = number(at + 42, 4), at + 46 + nameLength <= data.count
            else { throw Problem.damaged }
            guard flags & 1 == 0 else { throw Problem.encrypted }
            let name = String(decoding: data[(at + 46)..<(at + 46 + nameLength)], as: UTF8.self).lowercased()
            if entries[name] == nil {
                entries[name] = Entry(method: method, crc: UInt32(crc), packedSize: packedSize, size: size, offset: offset)
            }
            at += 46 + nameLength + extra + comment
        }
    }

    /// The little-endian number in `bytes` bytes, or nil past the end.
    private func number(_ at: Int, _ bytes: Int) -> Int? {
        guard at >= 0, at + bytes <= data.count else { return nil }
        return (0..<bytes).reduce(0) { $0 | Int(data[at + $1]) << (8 * $1) }
    }

    /// One file, or nil if there's none by that name (in any case, as
    /// Office has it).
    mutating func file(_ path: String) throws -> Data? {
        guard let entry = entries[path.lowercased()] else { return nil }
        // Sizes past 4 GB, written as all ones, are past the limit anyway.
        guard entry.size <= allowance else { throw Problem.tooLarge }
        guard number(entry.offset, 4) == 0x04034B50, let name = number(entry.offset + 26, 2), let extra = number(entry.offset + 28, 2)
        else { throw Problem.damaged }
        let start = entry.offset + 30 + name + extra
        guard start + entry.packedSize <= data.count else { throw Problem.damaged }
        let packed = data[start..<(start + entry.packedSize)]
        let unpacked: Data
        switch entry.method {
        case 0: unpacked = Data(packed)
        case 8: unpacked = try Self.inflate(packed, upTo: entry.size)
        default: throw Problem.damaged
        }
        guard unpacked.count == entry.size, PPTXPackage.crc32(unpacked) == entry.crc else { throw Problem.damaged }
        allowance -= unpacked.count
        return unpacked
    }

    /// Stops at the size the archive gave, whatever it really unpacks to.
    private static func inflate(_ packed: Data, upTo size: Int) throws -> Data {
        var rest = packed, out = Data()
        do {
            let filter = try InputFilter<Data>(.decompress, using: .zlib) { count in
                defer { rest = rest.dropFirst(count) }
                return rest.isEmpty ? nil : Data(rest.prefix(count))
            }
            while out.count <= size, let part = try filter.readData(ofLength: 65_536), !part.isEmpty { out.append(part) }
        } catch {
            throw Problem.damaged
        }
        return out
    }
}
