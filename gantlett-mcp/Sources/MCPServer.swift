import Foundation

/// The Model Context Protocol over stdio: one JSON-RPC 2.0 message per line
/// on stdin, each response as one line on stdout, and anything for a person
/// on stderr. It knows the lifecycle (`initialize`, `ping`) and the tools
/// capability, and hands tool calls to `ChartTools`; everything about charts
/// lives there.
struct MCPServer {
    /// Newest first. A client asking for one of these gets it back;
    /// anything else is offered the newest, per the spec's negotiation.
    static let supportedProtocolVersions = ["2025-11-25", "2025-06-18", "2025-03-26", "2024-11-05"]
    static let serverName = "gantlett"
    static let serverVersion = "1.0"

    /// Reads requests until stdin closes.
    func run() {
        while let line = readLine(strippingNewline: true) {
            guard !line.trimmingCharacters(in: .whitespaces).isEmpty else { continue }
            if let reply = handle(line: line) {
                FileHandle.standardOutput.write(Data((reply + "\n").utf8))
            }
        }
    }

    /// One message in, at most one message out: notifications, and
    /// responses the client sent us, get no reply.
    func handle(line: String) -> String? {
        guard let object = try? JSONSerialization.jsonObject(with: Data(line.utf8)),
              let message = object as? [String: Any]
        else {
            return Self.encode(["jsonrpc": "2.0", "id": NSNull(),
                                "error": ["code": -32700, "message": "Parse error: expected one JSON-RPC message per line"]])
        }
        guard let method = message["method"] as? String else { return nil }
        guard let id = message["id"], !(id is NSNull) else { return nil }
        let params = message["params"] as? [String: Any] ?? [:]

        let result: [String: Any]
        switch method {
        case "initialize":
            result = initialize(params)
        case "ping":
            result = [:]
        case "tools/list":
            result = ["tools": ChartTools.definitions]
        case "tools/call":
            guard let name = params["name"] as? String else {
                return Self.error(id: id, code: -32602, message: "tools/call needs a tool name")
            }
            guard ChartTools.names.contains(name) else {
                return Self.error(id: id, code: -32602, message: "Unknown tool: \(name)")
            }
            let outcome = ChartTools.call(name, arguments: params["arguments"] as? [String: Any] ?? [:])
            result = ["content": [["type": "text", "text": outcome.text]], "isError": outcome.isError]
        default:
            return Self.error(id: id, code: -32601, message: "Method not found: \(method)")
        }
        return Self.encode(["jsonrpc": "2.0", "id": id, "result": result])
    }

    private func initialize(_ params: [String: Any]) -> [String: Any] {
        let requested = params["protocolVersion"] as? String ?? ""
        let version = Self.supportedProtocolVersions.contains(requested) ? requested : Self.supportedProtocolVersions[0]
        return [
            "protocolVersion": version,
            "capabilities": ["tools": ["listChanged": false]],
            "serverInfo": ["name": Self.serverName, "version": Self.serverVersion],
            "instructions": ChartTools.instructions,
        ]
    }

    private static func error(id: Any, code: Int, message: String) -> String? {
        encode(["jsonrpc": "2.0", "id": id, "error": ["code": code, "message": message]])
    }

    private static func encode(_ object: [String: Any]) -> String? {
        guard let data = try? JSONSerialization.data(withJSONObject: object, options: [.sortedKeys, .withoutEscapingSlashes])
        else { return nil }
        return String(decoding: data, as: UTF8.self)
    }
}
