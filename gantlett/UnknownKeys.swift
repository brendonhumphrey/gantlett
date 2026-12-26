import Foundation

/// Any JSON value, held as it was read so it can be written back.
nonisolated enum JSONValue: Codable, Equatable, Sendable {
    case null
    case bool(Bool)
    case integer(Int64)
    case number(Double)
    case string(String)
    case array([JSONValue])
    case object([String: JSONValue])

    /// 1 and 1.0 are the same number, and a file doesn't tell them apart.
    static func == (a: JSONValue, b: JSONValue) -> Bool {
        switch (a, b) {
        case (.null, .null): true
        case (.bool(let a), .bool(let b)): a == b
        case (.integer(let a), .integer(let b)): a == b
        case (.number(let a), .number(let b)): a == b
        case (.integer(let a), .number(let b)), (.number(let b), .integer(let a)): Double(a) == b
        case (.string(let a), .string(let b)): a == b
        case (.array(let a), .array(let b)): a == b
        case (.object(let a), .object(let b)): a == b
        default: false
        }
    }

    init(from decoder: Decoder) throws {
        let container = try decoder.singleValueContainer()
        if container.decodeNil() {
            self = .null
        } else if let value = try? container.decode(Bool.self) {
            self = .bool(value)
        } else if let value = try? container.decode(Int64.self) {
            // Before Double, which would lose the end of a long ID.
            self = .integer(value)
        } else if let value = try? container.decode(Double.self) {
            self = .number(value)
        } else if let value = try? container.decode(String.self) {
            self = .string(value)
        } else if let value = try? container.decode([JSONValue].self) {
            self = .array(value)
        } else {
            self = .object(try container.decode([String: JSONValue].self))
        }
    }

    func encode(to encoder: Encoder) throws {
        var container = encoder.singleValueContainer()
        switch self {
        case .null: try container.encodeNil()
        case .bool(let value): try container.encode(value)
        case .integer(let value): try container.encode(value)
        case .number(let value): try container.encode(value)
        case .string(let value): try container.encode(value)
        case .array(let value): try container.encode(value)
        case .object(let value): try container.encode(value)
        }
    }
}

/// The keys of a saved object that this build doesn't know, kept so that
/// saving a file a later build wrote doesn't strip what it added (see
/// `docs/spec/external-ids.md`, "First: unknown keys survive").
///
/// Everything saved in a chart that holds one decodes it after its own
/// keys and encodes it alongside them. That means its `encode(to:)` is
/// written by hand: **a new property needs a line there** as well as in
/// `init(from:)` and `CodingKeys`, or it won't be saved.
nonisolated struct UnknownKeys: Equatable, Sendable {
    private(set) var values: [String: JSONValue] = [:]

    private struct AnyKey: CodingKey {
        let stringValue: String
        var intValue: Int? { nil }
        init(_ string: String) { stringValue = string }
        init?(stringValue: String) { self.stringValue = stringValue }
        init?(intValue: Int) { nil }
    }

    init() {}

    /// Every key of `decoder`'s object that isn't one of `Known`, or in
    /// `ignoring`: keys somebody else writes.
    init<Known: CodingKey>(from decoder: Decoder, besides known: Known.Type, ignoring: Set<String> = []) throws {
        let container = try decoder.container(keyedBy: AnyKey.self)
        for key in container.allKeys where Known(stringValue: key.stringValue) == nil && !ignoring.contains(key.stringValue) {
            values[key.stringValue] = try container.decode(JSONValue.self, forKey: key)
        }
    }

    /// Writes them beside whatever else `encoder`'s object holds.
    func encode(to encoder: Encoder) throws {
        guard !values.isEmpty else { return }
        var container = encoder.container(keyedBy: AnyKey.self)
        for (key, value) in values {
            try container.encode(value, forKey: AnyKey(key))
        }
    }

    /// Takes out what `read` makes of the value under `key`, for a key this
    /// build knows but might not understand: one it can't read stays here,
    /// and is written back as it was.
    mutating func take<Value>(_ key: String, _ read: (JSONValue) -> Value?) -> Value? {
        guard let value = values[key].flatMap(read) else { return nil }
        values[key] = nil
        return value
    }

    /// These keys with `value` under `key`, or as they are when it's nil.
    func adding(_ value: JSONValue?, as key: String) -> UnknownKeys {
        guard let value else { return self }
        var copy = self
        copy.values[key] = value
        return copy
    }

    /// Forgets a reference this build couldn't read, for a copy of what
    /// held it (see `GanttItem.disconnect()`).
    mutating func dropExternalReference() {
        values["external"] = nil
    }
}
