import Foundation

/// Pulls the first plausible `OperationBatch` out of free-form assistant
/// text. Needed because the Claude Code CLI backend can't use tool-use —
/// it replies with prose plus (ideally) a fenced JSON block — and because
/// even the API backend's plain-text fallback needs the same robustness.
nonisolated enum JSONExtractor {
    static func firstBatch(in text: String) -> OperationBatch? {
        for block in fencedBlocks(in: text).reversed() {
            if let batch = decode(block) { return batch }
        }
        for candidate in braceBalancedCandidates(in: text).reversed() {
            if let batch = decode(candidate) { return batch }
        }
        return nil
    }

    /// The reply as the person should read it: `text` without the batch it carried, which is
    /// what's left of a CLI reply ("a sentence or two, then a fenced json block") when the
    /// batch has no summary of its own. Only JSON that decodes as a batch is removed, so a
    /// code sample the answer is actually about stays.
    static func prose(in text: String) -> String {
        var kept: [String] = []
        var fence: [String] = []
        var inFence = false
        for line in text.components(separatedBy: "\n") {
            if line.trimmingCharacters(in: .whitespaces).hasPrefix("```") {
                if inFence {
                    let body = fence.dropFirst().joined(separator: "\n")
                    if decode(body) == nil { kept += fence + [line] }
                    inFence = false
                } else {
                    fence = [line]
                    inFence = true
                }
            } else if inFence {
                fence.append(line)
            } else {
                kept.append(line)
            }
        }
        if inFence { kept += fence }
        var result = kept.joined(separator: "\n")
        if let bare = braceBalancedCandidates(in: result).last(where: { decode($0) != nil }),
           let range = result.range(of: bare, options: .backwards) {
            result.removeSubrange(range)
        }
        return result.trimmingCharacters(in: .whitespacesAndNewlines)
    }

    // MARK: - Candidate extraction

    private static func fencedBlocks(in text: String) -> [String] {
        var blocks: [String] = []
        var current: [String] = []
        var inFence = false
        for line in text.components(separatedBy: "\n") {
            let trimmed = line.trimmingCharacters(in: .whitespaces)
            if trimmed.hasPrefix("```") {
                if inFence {
                    blocks.append(current.joined(separator: "\n"))
                    current = []
                    inFence = false
                } else {
                    inFence = true
                    current = []
                }
            } else if inFence {
                current.append(line)
            }
        }
        return blocks
    }

    private static func braceBalancedCandidates(in text: String) -> [String] {
        let chars = Array(text)
        var candidates: [String] = []
        var index = 0
        while index < chars.count {
            if chars[index] == "{", let end = matchingBraceEnd(chars, start: index) {
                candidates.append(String(chars[index...end]))
                index = end + 1
            } else {
                index += 1
            }
        }
        return candidates
    }

    /// Depth-walks from an opening `{`, tracking string/escape state so a
    /// `"{"` or `"}"` inside a string literal doesn't throw off the count.
    private static func matchingBraceEnd(_ chars: [Character], start: Int) -> Int? {
        var depth = 0
        var inString = false
        var escaped = false
        var index = start
        while index < chars.count {
            let character = chars[index]
            if inString {
                if escaped {
                    escaped = false
                } else if character == "\\" {
                    escaped = true
                } else if character == "\"" {
                    inString = false
                }
            } else if character == "\"" {
                inString = true
            } else if character == "{" {
                depth += 1
            } else if character == "}" {
                depth -= 1
                if depth == 0 { return index }
            }
            index += 1
        }
        return nil
    }

    // MARK: - Decoding

    /// Only accepts a candidate that both decodes *and* genuinely contains
    /// an "operations" key — otherwise an unrelated JSON blob (the CLI's
    /// own result envelope, a stray schema example) would decode trivially
    /// into an empty, wrongly-accepted batch via `OperationBatch`'s
    /// lenient `decodeIfPresent`.
    private static func decode(_ jsonText: String) -> OperationBatch? {
        guard let data = jsonText.data(using: .utf8) else { return nil }
        guard let object = try? JSONSerialization.jsonObject(with: data) as? [String: Any],
              object["operations"] is [Any]
        else { return nil }
        return try? JSONDecoder().decode(OperationBatch.self, from: data)
    }
}
