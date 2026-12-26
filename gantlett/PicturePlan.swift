import Foundation
import Vision

// Plans from pictures (see docs/spec/interchange.md): a photo of a
// whiteboard, a printed schedule, or a screenshot, read on the device by
// Vision and turned into the task table a CSV import reads, so it's
// imported on exactly a CSV import's terms.

/// The text Vision found in a picture: its tables, each a list of rows of
/// cells, its lines in reading order, and the line it took for a title.
nonisolated struct RecognizedPicture: Equatable, Sendable {
    var tables: [[[String]]] = []
    var lines: [String] = []
    var title: String? = nil
}

nonisolated enum PicturePlanError: LocalizedError, Equatable {
    case nothingFound

    var errorDescription: String? {
        "No plan could be read from this picture. It needs a table of tasks, or a list with one task per line."
    }
}

/// Reads a picture with Vision's document recognition, on the device.
enum PictureRecognizer {
    static func recognize(url: URL) async throws -> RecognizedPicture {
        read(try await RecognizeDocumentsRequest().perform(on: url))
    }

    static func recognize(data: Data) async throws -> RecognizedPicture {
        read(try await RecognizeDocumentsRequest().perform(on: data))
    }

    private static func read(_ observations: [DocumentObservation]) -> RecognizedPicture {
        var picture = RecognizedPicture()
        for observation in observations {
            let document = observation.document
            for table in document.tables {
                picture.tables.append(table.rows.map { row in
                    row.map { $0.content.text.transcript.trimmingCharacters(in: .whitespacesAndNewlines) }
                })
            }
            picture.lines += document.text.transcript
                .components(separatedBy: .newlines)
                .map { $0.trimmingCharacters(in: .whitespaces) }
                .filter { !$0.isEmpty }
            if picture.title == nil { picture.title = document.title?.transcript.trimmingCharacters(in: .whitespacesAndNewlines) }
        }
        return picture
    }

    /// A picture's plan as a chart, through the CSV import.
    static func plan(from picture: RecognizedPicture, today: Date = .now) throws -> ImportedPlan {
        let csv = try PicturePlanReader.csv(from: picture, today: today)
        return try ChartInterchange.plan(from: Data(csv.utf8), format: .csv)
    }

    static func chart(from picture: RecognizedPicture, today: Date = .now) throws -> ChartModel {
        try plan(from: picture, today: today).chart
    }
}

/// Turns what a picture says into a CSV task table. Pure, so the rules can
/// be pinned without a picture: a table when there is one (the largest),
/// by its header row or, without one, by what its columns hold; otherwise
/// one task per line. Dates are read by the system's date recogniser and
/// durations as "10d", "2 weeks", "1 month"; anything left without dates
/// follows the item before it, finish to start.
nonisolated enum PicturePlanReader {
    static let defaultDuration = 5

    /// One task as read, before the plan is laid out.
    struct Row: Equatable {
        var id: String? = nil
        var name: String
        var kind: PrimitiveKind = .task
        var level = 1
        var start: Date? = nil
        var finish: Date? = nil
        var durationDays: Int? = nil
        var percent: Double? = nil
        var resources: String? = nil
        var predecessors: String? = nil
        var notes: String? = nil
    }

    static func csv(from picture: RecognizedPicture, today: Date = .now) throws -> String {
        let rows: [Row]
        if let table = picture.tables.filter({ $0.count >= 2 && ($0.map(\.count).max() ?? 0) >= 2 })
            .max(by: { $0.count < $1.count }) {
            rows = tableRows(table)
        } else {
            rows = lineRows(picture.lines, title: picture.title)
        }
        guard !rows.isEmpty else { throw PicturePlanError.nothingFound }
        return write(laidOut(rows, today: today))
    }

    // MARK: - Tables

    enum ColumnRole: Equatable {
        case header(String)
        case dates, durations, percents, sequence, words
    }

    static func tableRows(_ table: [[String]]) -> [Row] {
        let width = table.map(\.count).max() ?? 0
        let cells = table.map { $0 + Array(repeating: "", count: width - $0.count) }
        let headers = cells[0].map { CSVInterchange.standardHeader(for: $0) }
        let first = cells[0]
        let isHeader = headers.compactMap { $0 }.count >= 2
            || (headers.contains("Name") && !first.contains { isDate($0) || duration(in: $0) != nil })
        let body = isHeader ? Array(cells.dropFirst()) : cells

        // Each column's role: named by its header, or by what it holds.
        var roles: [ColumnRole] = (0..<width).map { column in
            if isHeader, let header = headers[column] { return .header(header) }
            return role(of: body.map { $0[column] })
        }
        if !roles.contains(.header("Name")) {
            // The wordiest column of words is the names.
            let words = roles.indices.filter { roles[$0] == .words }
            if let names = words.max(by: { letters(in: body, column: $0) < letters(in: body, column: $1) }) {
                roles[names] = .header("Name")
            }
        }
        guard let nameColumn = roles.firstIndex(of: .header("Name")) else { return [] }
        let dateColumns = roles.indices.filter { roles[$0] == .dates || roles[$0] == .header("Start") || roles[$0] == .header("Finish") }
        let hasLength = roles.contains { $0 == .durations || $0 == .header("Duration (days)") || $0 == .header("Finish") }
            || dateColumns.count >= 2

        var result: [Row] = []
        for cellsInRow in body {
            let name = cellsInRow[nameColumn].trimmingCharacters(in: .whitespacesAndNewlines)
            guard !name.isEmpty else { continue }
            var row = Row(name: name)
            var datesSeen = 0
            for (column, role) in roles.enumerated() where column != nameColumn {
                let value = cellsInRow[column].trimmingCharacters(in: .whitespacesAndNewlines)
                guard !value.isEmpty else { continue }
                switch role {
                case .header("Start"): row.start = firstDate(in: value)
                case .header("Finish"): row.finish = firstDate(in: value)
                case .header("Duration (days)"): row.durationDays = duration(in: value) ?? Int(Double(value.filter { $0.isNumber || $0 == "." }) ?? 0)
                case .header("% Complete"): row.percent = percent(in: value)
                case .header("Resources"): row.resources = value
                case .header("Predecessors"): row.predecessors = value
                case .header("Notes"): row.notes = value
                case .header("ID"), .sequence: row.id = value
                case .header("Type"): row.kind = value.lowercased().hasPrefix("milestone") ? .milestone
                    : value.lowercased().hasPrefix("summary") || value.lowercased().hasPrefix("phase") ? .summary : .task
                case .header("Outline Level"): row.level = Int(value.filter(\.isNumber)).map { max(1, $0) } ?? 1
                case .dates:
                    if datesSeen == 0 {
                        let match = dateMatches(in: value).first
                        row.start = match?.date
                        if let end = match?.end { row.finish = end }
                    } else {
                        row.finish = firstDate(in: value)
                    }
                    datesSeen += 1
                case .durations: row.durationDays = duration(in: value)
                case .percents: row.percent = percent(in: value)
                default: break
                }
            }
            // A table of names against single dates is a list of key dates.
            if !hasLength, row.start != nil, row.kind == .task { row.kind = .milestone }
            result.append(row)
        }
        return result
    }

    /// What most of a headerless column's cells hold.
    static func role(of column: [String]) -> ColumnRole {
        let filled = column.map { $0.trimmingCharacters(in: .whitespacesAndNewlines) }.filter { !$0.isEmpty }
        guard !filled.isEmpty else { return .words }
        func most(_ test: (String) -> Bool) -> Bool { Double(filled.filter(test).count) >= Double(filled.count) * 0.6 }
        if filled.allSatisfy({ Int($0) != nil }) {
            let numbers = filled.compactMap { Int($0) }
            return numbers == Array(numbers.indices.map { numbers[0] + $0 }) ? .sequence : .durations
        }
        if most({ $0.contains("%") && percent(in: $0) != nil }) { return .percents }
        if most({ duration(in: $0) != nil && firstDate(in: $0) == nil }) { return .durations }
        if most(isDate) { return .dates }
        return .words
    }

    private static func letters(in rows: [[String]], column: Int) -> Int {
        rows.reduce(0) { $0 + (column < $1.count ? $1[column].filter(\.isLetter).count : 0) }
    }

    // MARK: - Lines

    static func lineRows(_ lines: [String], title: String?) -> [Row] {
        var rows: [Row] = []
        var inPhase = false
        for raw in lines {
            var line = stripBullet(raw)
            guard !line.isEmpty else { continue }
            // The recogniser's title is left out, unless it's plan content itself.
            if let title, line.caseInsensitiveCompare(title) == .orderedSame,
               durationMatch(in: line) == nil, dateMatches(in: line).isEmpty { continue }
            if line.hasSuffix(":") {
                line.removeLast()
                let name = line.trimmingCharacters(in: .whitespaces)
                guard !name.isEmpty else { continue }
                rows.append(Row(name: name, kind: .summary, level: 1))
                inPhase = true
                continue
            }
            var row = Row(name: line, level: inPhase ? 2 : 1)
            var remainder = line
            if let (days, range) = durationMatch(in: remainder) {
                row.durationDays = days
                remainder.removeSubrange(range)
            }
            let dates = dateMatches(in: remainder)
            for match in dates.reversed() { remainder.removeSubrange(match.range) }
            switch dates.count {
            case 0: break
            case 1 where dates[0].end != nil:
                // "2 Nov to 13 Nov" is read as one range.
                row.start = dates[0].date
                row.finish = dates[0].end
            case 1:
                row.start = dates[0].date
                if row.durationDays == nil { row.kind = .milestone }
            default:
                row.start = dates[0].date
                row.finish = dates[1].date
            }
            let name = tidy(remainder)
            row.name = name.isEmpty ? line : name
            rows.append(row)
        }
        return rows
    }

    private static func stripBullet(_ line: String) -> String {
        var text = line.trimmingCharacters(in: .whitespaces)
        let pattern = #"^(?:[-–—•*·▪◦☐☑✓✔>]+|\(?\d{1,3}[.)]|\[[ xX]?\])\s*"#
        if let range = text.range(of: pattern, options: .regularExpression) { text.removeSubrange(range) }
        return text.trimmingCharacters(in: .whitespaces)
    }

    /// A name with the dates and durations taken out: the separators they
    /// leave behind trimmed, and runs of spaces closed.
    private static func tidy(_ text: String) -> String {
        let collapsed = text.replacingOccurrences(of: #"\s{2,}"#, with: " ", options: .regularExpression)
        let separators = CharacterSet(charactersIn: " -–—:,;()[]|/→>")
        var name = collapsed.trimmingCharacters(in: separators)
        name = name.replacingOccurrences(of: #"\s+(?:to|until|till|from|by|for|on)$"#, with: "", options: [.regularExpression, .caseInsensitive])
        name = name.replacingOccurrences(of: #"^(?:from|on|by)\s+"#, with: "", options: [.regularExpression, .caseInsensitive])
        return name.trimmingCharacters(in: separators)
    }

    // MARK: - Laying out

    /// Gives every row a schedule: its own dates where it has them, and
    /// otherwise the finish of the row before, linked finish to start, the
    /// first starting today. A summary spans what's beneath it.
    static func laidOut(_ rows: [Row], today: Date) -> [(row: Row, id: String, start: Date, finish: Date)] {
        let calendar = Calendar.current
        func add(_ days: Int, to date: Date) -> Date { calendar.date(byAdding: .day, value: days, to: date) ?? date }
        var out: [(row: Row, id: String, start: Date, finish: Date)] = []
        var previous: (id: String, finish: Date)?
        var usedIDs = Set<String>()
        for (index, original) in rows.enumerated() {
            var row = original
            var id = row.id ?? "\(index + 1)"
            if usedIDs.contains(id) { id = "\(index + 1)" }
            usedIDs.insert(id)
            if row.kind == .summary {
                out.append((row, id, today, today))
                continue
            }
            let length = row.kind == .milestone ? 0 : max(1, row.durationDays ?? defaultDuration)
            let start: Date
            if let given = row.start ?? row.finish.map({ add(-(length - 1), to: $0) }) {
                start = calendar.startOfDay(for: given)
            } else if let previous {
                start = add(1, to: previous.finish)
                if row.predecessors == nil { row.predecessors = "\(previous.id)FS" }
            } else {
                start = calendar.startOfDay(for: today)
            }
            let finish: Date
            if row.kind == .milestone {
                finish = start
            } else if let given = row.finish, given >= start {
                finish = calendar.startOfDay(for: given)
            } else {
                finish = add(length - 1, to: start)
            }
            out.append((row, id, start, finish))
            // A milestone's day is its own finish; what follows starts after it.
            previous = (id, row.kind == .milestone ? add(-1, to: start) : finish)
        }
        // A summary spans the rows beneath it.
        for index in out.indices where out[index].row.kind == .summary {
            let children = out[(index + 1)...].prefix { $0.row.kind != .summary && $0.row.level > out[index].row.level }
            if let first = children.map(\.start).min(), let last = children.map(\.finish).max() {
                out[index].start = first
                out[index].finish = last
            }
        }
        return out
    }

    // MARK: - Writing

    static func write(_ rows: [(row: Row, id: String, start: Date, finish: Date)]) -> String {
        let formatter = DateFormatter()
        formatter.locale = Locale(identifier: "en_US_POSIX")
        formatter.timeZone = .current
        formatter.dateFormat = "yyyy-MM-dd"
        func quoted(_ value: String?) -> String {
            guard let value, !value.isEmpty else { return "" }
            guard value.contains(where: { $0 == "," || $0 == "\"" || $0 == "\n" }) else { return value }
            return "\"" + value.replacingOccurrences(of: "\"", with: "\"\"") + "\""
        }
        var lines = ["ID,Name,Type,Outline Level,Start,Finish,% Complete,Resources,Predecessors,Notes"]
        for entry in rows {
            let row = entry.row
            let type = switch row.kind {
            case .milestone: "Milestone"
            case .summary: "Summary"
            default: "Task"
            }
            let fields: [String] = [
                quoted(entry.id), quoted(row.name), type, "\(row.level)",
                formatter.string(from: entry.start), formatter.string(from: entry.finish),
                row.percent.map { "\(Int($0.rounded()))" } ?? "", quoted(row.resources), quoted(row.predecessors), quoted(row.notes),
            ]
            lines.append(fields.joined(separator: ","))
        }
        return lines.joined(separator: "\n") + "\n"
    }

    // MARK: - Reading values

    private static let detector = try? NSDataDetector(types: NSTextCheckingResult.CheckingType.date.rawValue)

    /// The dates in `text`, each with the day a range written as one ("2 Nov
    /// to 13 Nov") ends on, which the recogniser reads as a date and a length.
    static func dateMatches(in text: String) -> [(date: Date, end: Date?, range: Range<String.Index>)] {
        guard let detector else { return [] }
        let whole = NSRange(text.startIndex..., in: text)
        return detector.matches(in: text, range: whole).compactMap { match in
            guard let date = match.date, let range = Range(match.range, in: text) else { return nil }
            let end = match.duration >= 86_400 ? date.addingTimeInterval(match.duration) : nil
            return (date, end, range)
        }
    }

    static func firstDate(in text: String) -> Date? { dateMatches(in: text).first?.date }

    /// Whether a cell is essentially a date: one found covering most of it.
    static func isDate(_ text: String) -> Bool {
        let trimmed = text.trimmingCharacters(in: .whitespacesAndNewlines)
        guard let match = dateMatches(in: trimmed).first, !trimmed.isEmpty else { return false }
        return Double(trimmed[match.range].count) >= Double(trimmed.count) * 0.6
    }

    private static let durationPattern = #"(?i)(?<![\w/])(\d+(?:[.,]\d+)?)\s*(days?|d|weeks?|wks?|w|months?|mos?)(?![\w/])"#

    static func durationMatch(in text: String) -> (days: Int, range: Range<String.Index>)? {
        guard let range = text.range(of: durationPattern, options: .regularExpression) else { return nil }
        let match = String(text[range])
        let number = Double(match.prefix { $0.isNumber || $0 == "." || $0 == "," }.replacingOccurrences(of: ",", with: ".")) ?? 0
        let unit = match.drop { $0.isNumber || $0 == "." || $0 == "," || $0 == " " }.lowercased()
        let perUnit: Double = unit.hasPrefix("w") ? 7 : unit.hasPrefix("m") ? 30 : 1
        let days = Int((number * perUnit).rounded())
        return days > 0 ? (days, range) : nil
    }

    static func duration(in text: String) -> Int? { durationMatch(in: text)?.days }

    static func percent(in text: String) -> Double? {
        guard let range = text.range(of: #"\d{1,3}(?:\.\d+)?\s*%"#, options: .regularExpression) else { return nil }
        return Double(text[range].filter { $0.isNumber || $0 == "." }).map { min(100, $0) }
    }
}
