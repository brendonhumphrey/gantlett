import Foundation
import Testing
@testable import gantlett

/// A whole assistant turn, from send to the chart, with a stub standing in for the model.
@MainActor
struct ConversationTests {
    @Test func aReplyLandsAsOneEdit() async throws {
        let (conversation, recorder) = make(reply: try reply(Fixtures.plan))
        let project = ChartProject(chart: ChartModel(projectStart: TestSupport.monday))
        var edits: [(ChartProject, [UUID])] = []
        conversation.composerText = "three week design, six week build, then go live"
        conversation.send(project: { project }, sheetID: project.activeSheetID,
                          applyEdit: { edits.append(($0, $1)) }, requestConfirmation: { _ in true })
        try await finish(conversation)

        #expect(recorder.requests.count == 1)
        #expect(recorder.requests[0].userText == "three week design, six week build, then go live")
        #expect(edits.count == 1)                                   // one commit, so one ⌘Z
        #expect(edits[0].0.activeChart.items.count == 3)
        #expect(edits[0].1.count == 3)                              // what to select afterwards
        #expect(conversation.turns.last?.text == "Added")
    }

    /// Applied to the document as it is when the answer arrives, by the references handed
    /// out when the message was sent, so nothing done while waiting is lost.
    @Test func editsMadeWhileWaitingSurvive() async throws {
        let (conversation, _) = make(reply: try reply(#"{"operations":[{"op":"updateItem","ref":"A","name":"Alpha"}]}"#))
        var chart = ChartModel(projectStart: TestSupport.monday)
        chart.place(0, 5)
        chart.items[0].name = "A"
        var current = ChartProject(chart: chart)
        var result: ChartProject?
        conversation.composerText = "rename A to Alpha"
        conversation.send(project: { current }, sheetID: current.activeSheetID,
                          applyEdit: { edited, _ in result = edited }, requestConfirmation: { _ in true })
        var waiting = current.activeChart
        waiting.place(3, 2, row: 1)                                  // the person carries on meanwhile
        current.activeChart = waiting
        try await finish(conversation)

        let items = try #require(result).activeChart.items
        #expect(items.count == 2)
        #expect(items.contains { $0.name == "Alpha" })
    }

    @Test func theChatShowsWordsNotJSON() async throws {
        let text = "I need to know which phases you mean.\n\n```json\n{\"operations\": []}\n```"
        let (conversation, _) = make(reply: AITurnResponse(assistantText: text, batch: OperationBatch(operations: [])))
        let project = ChartProject()
        conversation.composerText = "plan it"
        conversation.send(project: { project }, sheetID: project.activeSheetID, applyEdit: { _, _ in }, requestConfirmation: { _ in true })
        try await finish(conversation)
        #expect(conversation.turns.last?.text == "I need to know which phases you mean.")
    }

    @Test func aCodebaseNeedsABackendThatCanReadOne() async throws {
        let (conversation, recorder) = make(reply: try reply(Fixtures.plan))
        conversation.codebase = URL(fileURLWithPath: "/tmp")
        let project = ChartProject()
        conversation.composerText = "plan a port"
        conversation.send(project: { project }, sheetID: project.activeSheetID, applyEdit: { _, _ in }, requestConfirmation: { _ in true })
        try await finish(conversation)
        #expect(recorder.requests.isEmpty)
        #expect(conversation.turns.last?.isError == true)
        #expect(conversation.turns.last?.text.contains("can't read a codebase") == true)
    }

    @Test func aCodebaseIsPassedToABackendThatCan() async throws {
        let (conversation, recorder) = make(reply: try reply(Fixtures.plan), readsCodebases: true)
        conversation.codebase = URL(fileURLWithPath: "/tmp/some repo")
        let project = ChartProject()
        conversation.composerText = "plan a port"
        conversation.send(project: { project }, sheetID: project.activeSheetID, applyEdit: { _, _ in }, requestConfirmation: { _ in true })
        try await finish(conversation)
        #expect(recorder.requests.first?.codebasePath == "/tmp/some repo")
    }

    @Test func aReviewedBatchCanBeDeclined() async throws {
        let (conversation, _) = make(reply: try reply(Fixtures.plan), confirmsEdits: true)
        let project = ChartProject(chart: ChartModel(projectStart: TestSupport.monday))
        var asked: AIConfirmationRequest?
        var edits = 0
        conversation.composerText = "plan it"
        conversation.send(project: { project }, sheetID: project.activeSheetID, applyEdit: { _, _ in edits += 1 },
                          requestConfirmation: { asked = $0; return false })
        try await finish(conversation)
        #expect(asked?.changes?.count == 5)                         // listed in words for review
        #expect(edits == 0)                                          // declined: nothing to undo
        #expect(conversation.turns.last?.problems.first?.contains("chose not to") == true)
    }

    @Test func deletingMostOfTheChartIsConfirmed() async throws {
        var chart = ChartModel(projectStart: TestSupport.monday)
        for row in 0..<10 { chart.place(0, 2, row: row) }
        let deletes = (1...8).map { ##"{"op":"deleteItem","ref":"#\##($0)"}"## }.joined(separator: ",")
        let (conversation, _) = make(reply: try reply(#"{"operations":[\#(deletes)]}"#))
        let project = ChartProject(chart: chart)
        var asked: AIConfirmationRequest?
        var result: ChartProject?
        conversation.composerText = "clear most of it"
        conversation.send(project: { project }, sheetID: project.activeSheetID, applyEdit: { edited, _ in result = edited },
                          requestConfirmation: { asked = $0; return true })
        try await finish(conversation)
        #expect(asked?.report.destructiveCount == 8)
        #expect(asked?.changes == nil)                               // a question about deletions, not a review
        #expect(result?.activeChart.items.count == 2)
    }

    // MARK: Helpers

    private func make(reply: AITurnResponse, confirmsEdits: Bool = false,
                      readsCodebases: Bool = false) -> (AIConversation, StubBackend.Recorder) {
        let recorder = StubBackend.Recorder()
        let backend = StubBackend(reply: reply, recorder: recorder, confirmsEdits: confirmsEdits, readsCodebases: readsCodebases)
        let settings = AISettingsSnapshot(backendKind: .apiKey, modelID: "test", cliPathOverride: nil, apiKey: nil)
        return (AIConversation(settings: { settings }, backendFactory: { _ in backend }), recorder)
    }

    private func reply(_ json: String) throws -> AITurnResponse {
        let batch = try JSONDecoder().decode(OperationBatch.self, from: Data(json.utf8))
        return AITurnResponse(assistantText: json, batch: batch)
    }

    private func finish(_ conversation: AIConversation) async throws {
        for _ in 0..<500 where conversation.isSending {
            try await Task.sleep(for: .milliseconds(10))
        }
        #expect(!conversation.isSending, "the turn never finished")
    }
}

/// Answers every turn with the same reply, and remembers what it was asked.
nonisolated struct StubBackend: AIBackend {
    final class Recorder: @unchecked Sendable {
        private let lock = NSLock()
        private var stored: [AITurnRequest] = []
        var requests: [AITurnRequest] { lock.withLock { stored } }
        func record(_ request: AITurnRequest) { lock.withLock { stored.append(request) } }
    }

    let reply: AITurnResponse
    let recorder: Recorder
    let confirmsEdits: Bool
    let readsCodebases: Bool

    var displayName: String { "Stub" }
    func preflight() async throws {}
    func send(_ request: AITurnRequest) async throws -> AITurnResponse {
        recorder.record(request)
        return reply
    }
}
