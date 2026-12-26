import CoreGraphics
import Foundation
import FoundationModels
import ImageIO
#if os(macOS)
import Security
#endif

/// Answers turns with Apple's own models through the Foundation Models
/// framework: the on-device model (free, private, offline, and needing no
/// account or key, which makes it the iPad's natural assistant) or the
/// Private Cloud Compute model (larger, still private, within a quota).
///
/// It produces the same `OperationBatch` as the Claude backends, from the
/// same schema: `AIPromptBuilder.operationsSchemaJSON` is converted into a
/// `GenerationSchema` (see `GenerationSchemaConverter`), so guided
/// generation guarantees the reply's shape and the result decodes with
/// the same lenient parser and lands through the same applier.
///
/// The on-device model's context window is 8K tokens, which the prompt,
/// the schema, the chart, the history, and the reply all have to share.
/// So that tier gets `AIPromptBuilder.compactSystemPrompt`, a schema
/// without per-field descriptions, a smaller chart snapshot, and a short
/// history. Private Cloud Compute (32K) gets what the Claude backends get.
nonisolated struct AppleIntelligenceBackend: AIBackend {
    enum Tier: Sendable {
        case onDevice
        case privateCloud
    }

    let tier: Tier

    var displayName: String {
        switch tier {
        case .onDevice: "Apple Intelligence (on device)"
        case .privateCloud: "Apple Intelligence (Private Cloud Compute)"
        }
    }

    var systemPrompt: String {
        tier == .onDevice ? AIPromptBuilder.compactSystemPrompt : AIPromptBuilder.systemPrompt
    }

    /// About 3,200 tokens of chart on device (the snapshot's JSON measures
    /// about 2.75 bytes a token). With the compact instructions (about 430)
    /// and the description-free schema (about 570), that leaves roughly
    /// 4,000 of the model's 8,192 for history, the request, and the reply.
    var maxSnapshotLength: Int {
        tier == .onDevice ? 9_000 : ChartSnapshotEncoder.maxEncodedLength
    }

    var maxHistoryTurns: Int {
        tier == .onDevice ? 4 : 12
    }

    /// The on-device model gets simple edits on small charts right, but
    /// on a chart that fills its context it answers questions with edits
    /// and drops links it was asked for. So its edits are always reviewed
    /// first, and a chart it can't see whole is sent elsewhere.
    var confirmsEdits: Bool { tier == .onDevice }
    var seesDesignReview: Bool { tier != .onDevice }
    var needsWholeChart: Bool { tier == .onDevice }
    /// Its per-operation schema has no tab operations, and on device there
    /// isn't room for a second chart anyway.
    var seesOtherTabs: Bool { false }

    /// A cap the grammar enforces, which also stops a small model that
    /// starts repeating itself before it fills the context window. An
    /// on-device reply has about 2,000 tokens to spend, and an operation
    /// takes 40-80 of them.
    var maxOperations: Int {
        tier == .onDevice ? 24 : AILimits.maxOperationsPerBatch
    }

    func preflight() async throws {
        if let problem = Self.unavailableReason(for: tier) {
            throw AIError(message: problem)
        }
    }

    func send(_ request: AITurnRequest) async throws -> AITurnResponse {
        let schema = try GenerationSchemaConverter.schema(
            from: AIPromptBuilder.operationsSchemaObject,
            includeDescriptions: tier == .privateCloud,
            maxOperations: maxOperations
        )
        let text = Self.promptText(for: request)
        let image = request.images.first.flatMap(Self.cgImage)

        let session: LanguageModelSession
        let supportsVision: Bool
        switch tier {
        case .onDevice:
            let model = SystemLanguageModel.default
            supportsVision = model.capabilities.contains(.vision)
            session = LanguageModelSession(model: model, instructions: request.systemPrompt)
        case .privateCloud:
            let model = PrivateCloudComputeLanguageModel()
            supportsVision = model.capabilities.contains(.vision)
            session = LanguageModelSession(model: model, instructions: request.systemPrompt)
        }
        if image != nil && !supportsVision {
            throw AIError(message: "\(displayName) can't read images. Remove the attachment, or switch to a Claude backend in Settings.")
        }

        let prompt = Prompt {
            text
            if let image {
                Attachment(image)
            }
        }

        let content: GeneratedContent
        do {
            content = try await session.respond(to: prompt, schema: schema).content
        } catch {
            throw AIError(message: Self.describe(error, tier: tier))
        }

        guard let batch = try? JSONDecoder().decode(OperationBatch.self, from: Data(content.jsonString.utf8)) else {
            throw AIError(message: "\(displayName) replied in a shape the app couldn't read. Try rephrasing the request.")
        }
        return AITurnResponse(assistantText: batch.summary ?? "", batch: batch)
    }

    // MARK: - Prompt

    /// The Claude API replays history as separate messages; a fresh
    /// session per turn is simplest here, so prior turns are folded into
    /// the prompt as a transcript instead, ahead of the request and the
    /// chart it applies to.
    private static func promptText(for request: AITurnRequest) -> String {
        var parts: [String] = []
        if !request.history.isEmpty {
            let lines = request.history.map { message in
                "\(message.role == .user ? "Person" : "You"): \(message.text)"
            }
            parts.append("Conversation so far:\n" + lines.joined(separator: "\n"))
        }
        parts.append("Request: \(request.userText)")
        parts.append(request.chartStateJSON)
        return parts.joined(separator: "\n\n")
    }

    private static func cgImage(from attachment: AIImageAttachment) -> CGImage? {
        guard let data = Data(base64Encoded: attachment.base64Data),
              let source = CGImageSourceCreateWithData(data as CFData, nil)
        else { return nil }
        return CGImageSourceCreateImageAtIndex(source, 0, nil)
    }

    // MARK: - Availability and errors

    /// Why `tier` can't answer right now, worded for the person, or nil
    /// when it can. Also what the Settings window shows beside the choice.
    static func unavailableReason(for tier: Tier) -> String? {
        switch tier {
        case .onDevice:
            switch SystemLanguageModel.default.availability {
            case .available:
                return nil
            case .unavailable(.deviceNotEligible):
                return "This device can't run Apple Intelligence. Choose a Claude backend in Settings instead."
            case .unavailable(.appleIntelligenceNotEnabled):
                return "Apple Intelligence is turned off. Turn it on in System Settings ▸ Apple Intelligence & Siri."
            case .unavailable(.modelNotReady):
                // Also what the framework reports when the Mac's language
                // and Siri's differ (the system records this as
                // `selectedSiriLanguageIneligible`), so the one fix that
                // waiting won't bring about is named here too.
                return "Apple Intelligence is still getting its model ready, which can take a while after it's first turned on. Try again shortly. If this persists, check that your device's language and Siri's language match."
            case .unavailable:
                return "Apple Intelligence isn't available right now."
            }
        case .privateCloud:
            // Private Cloud Compute is gated on a managed entitlement Apple
            // grants on request. Without it the model still reports itself
            // available, and a request then fails with an opaque
            // `LanguageModelError` -1, so the entitlement is checked first.
            if !hasPrivateCloudEntitlement {
                return "This build of Gantlett isn't entitled to use Private Cloud Compute. Choose the on-device model or a Claude backend in Settings."
            }
            let model = PrivateCloudComputeLanguageModel()
            switch model.availability {
            case .available:
                break
            case .unavailable(.deviceNotEligible):
                return "This device can't use Private Cloud Compute. Choose another backend in Settings."
            case .unavailable(.systemNotReady):
                return "Private Cloud Compute isn't ready yet. Check that Apple Intelligence is on and that your device's language and Siri's language match, then try again shortly."
            case .unavailable:
                return "Private Cloud Compute isn't available right now."
            }
            if model.quotaUsage.isLimitReached {
                return quotaMessage(resetDate: model.quotaUsage.resetDate)
            }
            return nil
        }
    }

    /// Whether the running app carries `com.apple.developer.private-cloud-compute`,
    /// which decides whether Settings offers Private Cloud Compute at all.
    /// iOS has no public way to read one's own entitlements, so the iPad
    /// goes by `iPadHasPrivateCloudEntitlement`, to be turned on once Apple
    /// grants the entitlement.
    static var hasPrivateCloudEntitlement: Bool {
        #if os(macOS)
        guard let task = SecTaskCreateFromSelf(nil) else { return false }
        let value = SecTaskCopyValueForEntitlement(task, "com.apple.developer.private-cloud-compute" as CFString, nil)
        return (value as? Bool) == true
        #else
        return iPadHasPrivateCloudEntitlement
        #endif
    }

    static let iPadHasPrivateCloudEntitlement = false

    private static func quotaMessage(resetDate: Date?) -> String {
        let when = resetDate.map { " It resets \($0.formatted(.relative(presentation: .named)))." } ?? ""
        return "You've reached the Private Cloud Compute usage limit.\(when) The on-device model and the Claude backends still work."
    }

    private static func describe(_ error: Error, tier: Tier) -> String {
        let tooLarge = tier == .onDevice
            ? "This chart and conversation are too large for the on-device model. Switch to Private Cloud Compute or a Claude backend in Settings, or start a new conversation."
            : "This chart and conversation are too large for Private Cloud Compute. Switch to a Claude backend in Settings, or start a new conversation."
        if let error = error as? LanguageModelError {
            switch error {
            case .contextSizeExceeded: return tooLarge
            case .guardrailViolation, .refusal: return "Apple Intelligence declined that request because of its content guidelines."
            case .rateLimited: return "Apple Intelligence is busy. Try again in a moment."
            default: return error.localizedDescription
            }
        }
        if let error = error as? PrivateCloudComputeLanguageModel.Error {
            switch error {
            case .quotaLimitReached(let details): return quotaMessage(resetDate: details.resetDate)
            case .networkFailure: return "Couldn't reach Private Cloud Compute. Check your connection, or switch to the on-device model."
            case .serviceUnavailable: return "Private Cloud Compute is unavailable right now. Try again later, or switch to the on-device model."
            @unknown default: return error.localizedDescription
            }
        }
        return error.localizedDescription
    }
}

/// Converts the JSON Schema the Claude backends are given
/// (`AIPromptBuilder.operationsSchemaJSON`) into a Foundation Models
/// `GenerationSchema`, so each field's type stays defined in one place.
/// Covers the subset that schema uses: objects with required and optional
/// properties, arrays, string enums, strings, numbers, integers, and
/// booleans.
///
/// The Claude schema is one flat operation object whose fields are all
/// optional, which Claude handles well. Apple's models don't: given that
/// shape they omit the fields that matter (an `addDependency` with no
/// `from`), fill in ones that don't apply (`workingDays` on a task), and
/// can run on until the context window is full. So the operation is
/// rebuilt here as one variant per `op`, each holding only the fields that
/// operation reads, with the ones it can't do without required.
nonisolated enum GenerationSchemaConverter {
    struct UnsupportedSchema: Error {
        var path: String
    }

    /// One `op`'s fields, in the order the model should write them. Names
    /// must match `operationsSchemaJSON`'s properties, which supply their
    /// types; `ChartOperationApplier` is what decides which fields an op
    /// reads.
    struct Variant {
        var op: OperationKind
        var required: [String] = []
        var optional: [String] = []
    }

    private static let itemFields = [
        "startDate", "durationDays", "row", "parent", "color", "notes", "allocatedHours", "resources",
        "showOnTimeline", "labelPosition", "percentComplete", "deadline", "locked", "sizeScale", "rotation", "horizontalTextAlign", "verticalTextAlign",
        "heightRows", "lineWeight", "gradientColor", "gradientAngle", "filled",
    ]
    private static let resourceFields = ["availability", "hoursPerDay", "workingDays"]

    /// `startDay` and `durationWeeks` are left out: they're alternative
    /// spellings of `startDate` and `durationDays`, and a small model does
    /// better with one way of saying a thing.
    static let variants: [Variant] = [
        Variant(op: .addItem, required: ["key", "kind", "name"], optional: itemFields),
        Variant(op: .updateItem, required: ["ref"], optional: ["name"] + itemFields),
        Variant(op: .deleteItem, required: ["ref"]),
        Variant(op: .addDependency, required: ["from", "to", "type"], optional: ["lagDays"]),
        Variant(op: .removeDependency, required: ["from", "to"]),
        Variant(op: .setProjectSpan, optional: ["projectStartDate", "projectEndDate"]),
        Variant(op: .addResource, required: ["resourceKey", "name"], optional: resourceFields),
        Variant(op: .updateResource, required: ["ref"], optional: ["name"] + resourceFields),
        Variant(op: .deleteResource, required: ["ref"]),
        Variant(op: .allocateResource, required: ["ref", "resource"]),
        Variant(op: .deallocateResource, required: ["ref", "resource"]),
        Variant(op: .levelResources, optional: ["items"]),
        Variant(op: .setBaseline, optional: ["name", "items"]),
        Variant(op: .clearBaseline, optional: ["name", "items"]),
        Variant(op: .compareBaseline, required: ["name"]),
        Variant(op: .distributeHorizontally, required: ["items"]),
        Variant(op: .distributeVertically, required: ["items"]),
        Variant(op: .sortRowsByStart),
        Variant(op: .removeEmptyRows),
        Variant(op: .importChart, required: ["format", "content"]),
        Variant(op: .addMarker, required: ["markerKey", "name", "markerKind"], optional: ["levels", "glyph", "description", "color"]),
        Variant(op: .updateMarker, required: ["marker"], optional: ["name", "levels", "glyph", "description", "color"]),
        Variant(op: .deleteMarker, required: ["marker"]),
        Variant(op: .setMarker, required: ["marker", "ref", "note"], optional: ["level"]),
        Variant(op: .clearMarker, required: ["marker", "ref"]),
        Variant(op: .setTheme, required: ["theme"], optional: ["restyle"]),
        Variant(op: .setColorRule, required: ["rule"], optional: ["marker", "restyle"]),
        Variant(op: .setPage, optional: ["showTitleBlock", "title", "subtitle", "titleDate", "titleDateValue", "slideFrame",
                                         "showLabelColumn", "labelColumnWidth", "labelPosition", "labelShowsDates", "labelShowsDuration", "labelShowsProgress",
                                         "hideWeekends", "weekLabels", "fiscalYearStart"]),
    ]

    static func schema(from json: [String: Any], includeDescriptions: Bool, maxOperations: Int) throws -> GenerationSchema {
        let batchProperties = json["properties"] as? [String: [String: Any]] ?? [:]
        let operationProperties = (batchProperties["operations"]?["items"] as? [String: Any])?["properties"]
            as? [String: [String: Any]] ?? [:]

        let operation = DynamicGenerationSchema(
            name: "Operation",
            anyOf: try variants.map { try variantSchema($0, fields: operationProperties, includeDescriptions: includeDescriptions) }
        )
        // `operations` before `summary`, so the summary describes edits
        // the model has already written rather than ones it goes on to
        // forget.
        let root = DynamicGenerationSchema(name: "OperationBatch", properties: [
            DynamicGenerationSchema.Property(
                name: "operations",
                schema: DynamicGenerationSchema(arrayOf: operation, maximumElements: maxOperations)
            ),
            DynamicGenerationSchema.Property(
                name: "summary",
                description: includeDescriptions ? batchProperties["summary"]?["description"] as? String : nil,
                schema: DynamicGenerationSchema(type: String.self)
            ),
        ])
        return try GenerationSchema(root: root, dependencies: [])
    }

    private static func variantSchema(_ variant: Variant, fields: [String: [String: Any]], includeDescriptions: Bool) throws -> DynamicGenerationSchema {
        let name = variant.op.rawValue
        let op = DynamicGenerationSchema.Property(
            name: "op",
            schema: DynamicGenerationSchema(name: "\(name)_op", anyOf: [name])
        )
        let rest = try (variant.required.map { ($0, false) } + variant.optional.map { ($0, true) }).map { key, isOptional in
            guard let field = fields[key] else { throw UnsupportedSchema(path: "\(name).\(key)") }
            return DynamicGenerationSchema.Property(
                name: key,
                description: includeDescriptions ? field["description"] as? String : nil,
                schema: try dynamicSchema(from: field, name: "\(name)_\(key)", includeDescriptions: includeDescriptions),
                isOptional: isOptional
            )
        }
        return DynamicGenerationSchema(name: name, properties: [op] + rest)
    }

    /// Converts one field's JSON Schema. `JSONSerialization` doesn't keep
    /// key order, and generation follows property order, so an object's
    /// properties are rebuilt required first, then alphabetically.
    static func dynamicSchema(from json: [String: Any], name: String, includeDescriptions: Bool) throws -> DynamicGenerationSchema {
        let description = includeDescriptions ? json["description"] as? String : nil
        if let choices = json["enum"] as? [String] {
            return DynamicGenerationSchema(name: name, description: description, anyOf: choices)
        }
        switch json["type"] as? String {
        case "object":
            let properties = json["properties"] as? [String: [String: Any]] ?? [:]
            let required = Set(json["required"] as? [String] ?? [])
            let ordered = properties.keys.sorted { lhs, rhs in
                let lhsRequired = required.contains(lhs), rhsRequired = required.contains(rhs)
                return lhsRequired == rhsRequired ? lhs < rhs : lhsRequired
            }
            let converted = try ordered.map { key in
                let property = properties[key] ?? [:]
                return DynamicGenerationSchema.Property(
                    name: key,
                    description: includeDescriptions ? property["description"] as? String : nil,
                    schema: try dynamicSchema(from: property, name: "\(name)_\(key)", includeDescriptions: includeDescriptions),
                    isOptional: !required.contains(key)
                )
            }
            return DynamicGenerationSchema(name: name, description: description, properties: converted)
        case "array":
            let items = json["items"] as? [String: Any] ?? ["type": "string"]
            return DynamicGenerationSchema(
                arrayOf: try dynamicSchema(from: items, name: "\(name)_item", includeDescriptions: includeDescriptions)
            )
        case "string": return DynamicGenerationSchema(type: String.self)
        case "number": return DynamicGenerationSchema(type: Double.self)
        case "integer": return DynamicGenerationSchema(type: Int.self)
        case "boolean": return DynamicGenerationSchema(type: Bool.self)
        default: throw UnsupportedSchema(path: name)
        }
    }
}
