import Foundation

/// Talks to the Anthropic Messages API directly with a user-supplied API
/// key. Uses tool-use to get a structured `OperationBatch` back; falls
/// back to `JSONExtractor` over the plain-text reply if the model didn't
/// use the tool for some reason.
nonisolated struct AnthropicAPIBackend: AIBackend {
    var displayName: String { "Anthropic API" }
    let apiKey: String
    let modelID: String

    func preflight() async throws {
        guard !apiKey.isEmpty else {
            throw AIError(message: "No Anthropic API key is set. Add one in Settings.")
        }
    }

    func send(_ request: AITurnRequest) async throws -> AITurnResponse {
        try await Self.perform(request, apiKey: apiKey, modelID: modelID)
    }

    /// Explicitly offloaded so the network call doesn't run on the caller's
    /// actor — under `SWIFT_APPROACHABLE_CONCURRENCY`, a plain `nonisolated
    /// func … async` called from the main actor runs *on* the main actor,
    /// so marking this `nonisolated` alone would not be enough.
    @concurrent
    private static func perform(_ request: AITurnRequest, apiKey: String, modelID: String) async throws -> AITurnResponse {
        var messages: [[String: Any]] = request.history.map {
            ["role": $0.role.rawValue, "content": $0.text]
        }

        var contentBlocks: [[String: Any]] = request.images.map { image in
            ["type": "image", "source": ["type": "base64", "media_type": image.mediaType, "data": image.base64Data]]
        }
        contentBlocks.append(["type": "text", "text": "\(request.userText)\n\n\(request.chartStateJSON)"])
        messages.append(["role": "user", "content": contentBlocks])

        let body: [String: Any] = [
            "model": modelID,
            "max_tokens": 4096,
            "system": request.systemPrompt,
            "messages": messages,
            "tools": [[
                "name": "apply_chart_operations",
                "description": "Apply a batch of edits to the Gantt chart. Reply with an empty operations list if no chart change is needed.",
                "input_schema": AIPromptBuilder.operationsSchemaObject
            ]],
            "tool_choice": ["type": "auto"]
        ]

        guard let bodyData = try? JSONSerialization.data(withJSONObject: body) else {
            throw AIError(message: "Failed to encode request body")
        }

        var urlRequest = URLRequest(url: URL(string: "https://api.anthropic.com/v1/messages")!)
        urlRequest.httpMethod = "POST"
        urlRequest.httpBody = bodyData
        urlRequest.setValue("application/json", forHTTPHeaderField: "Content-Type")
        urlRequest.setValue(apiKey, forHTTPHeaderField: "x-api-key")
        urlRequest.setValue("2023-06-01", forHTTPHeaderField: "anthropic-version")

        let data: Data
        let response: URLResponse
        do {
            (data, response) = try await URLSession.shared.data(for: urlRequest)
        } catch {
            throw AIError(message: "Network error: \(error.localizedDescription)")
        }

        guard let httpResponse = response as? HTTPURLResponse else {
            throw AIError(message: "Invalid response from server")
        }
        guard (200...299).contains(httpResponse.statusCode) else {
            throw AIError(message: extractErrorMessage(from: data) ?? "Request failed (HTTP \(httpResponse.statusCode))")
        }

        guard let json = try? JSONSerialization.jsonObject(with: data) as? [String: Any],
              let contentArray = json["content"] as? [[String: Any]]
        else {
            throw AIError(message: "Unexpected response format from the Anthropic API")
        }

        var assistantText = ""
        var batch: OperationBatch?
        for block in contentArray {
            guard let type = block["type"] as? String else { continue }
            if type == "text", let text = block["text"] as? String {
                assistantText += assistantText.isEmpty ? text : "\n\(text)"
            } else if type == "tool_use",
                      (block["name"] as? String) == "apply_chart_operations",
                      let input = block["input"],
                      let inputData = try? JSONSerialization.data(withJSONObject: input) {
                batch = try? JSONDecoder().decode(OperationBatch.self, from: inputData)
            }
        }

        if batch == nil, !assistantText.isEmpty {
            batch = JSONExtractor.firstBatch(in: assistantText)
        }

        return AITurnResponse(assistantText: assistantText, batch: batch)
    }

    private static func extractErrorMessage(from data: Data) -> String? {
        guard let json = try? JSONSerialization.jsonObject(with: data) as? [String: Any],
              let error = json["error"] as? [String: Any],
              let message = error["message"] as? String
        else { return nil }
        return message
    }
}
