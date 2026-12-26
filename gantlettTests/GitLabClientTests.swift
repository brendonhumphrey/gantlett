import Foundation
import Testing
@testable import gantlett

/// Stands in for GitLab: every request made with its configuration is answered by `answer`,
/// without a network. The port's tests do the same with a small server.
nonisolated final class StubGitLab: URLProtocol {
    struct Asked: Sendable {
        var url: URL
        var token: String?
        var verb = "GET"
        var body: [String: JSONValue] = [:]
        /// Still encoded.
        var path: String { URLComponents(url: url, resolvingAgainstBaseURL: false)?.percentEncodedPath ?? "" }
        func values(_ name: String) -> [String] {
            URLComponents(url: url, resolvingAgainstBaseURL: false)?.queryItems?.filter { $0.name == name }.compactMap(\.value) ?? []
        }
        subscript(_ name: String) -> String? { values(name).first }
    }
    struct Reply: Sendable {
        var status = 200
        var body = "[]"
        var headers: [String: String] = [:]
        /// Never answered.
        var isSilent = false
        /// Closed without an answer.
        var hangsUp = false
    }
    /// One stub's behaviour and what it was asked. Tests run side by side, so each has a host
    /// name of its own.
    final class Server: @unchecked Sendable {
        private let lock = NSLock()
        private var _asked: [Asked] = []
        private var _answer: @Sendable (Asked) -> Reply
        let host = "gitlab-\(UUID().uuidString.lowercased()).example.com"
        var address: String { "https://\(host)" }

        init(_ answer: @escaping @Sendable (Asked) -> Reply) {
            _answer = answer
            StubGitLab.lock.withLock { StubGitLab.servers[host] = self }
        }
        var asked: [Asked] { lock.withLock { _asked } }
        func answers(_ answer: @escaping @Sendable (Asked) -> Reply) { lock.withLock { _answer = answer } }
        fileprivate func reply(to asked: Asked) -> Reply {
            let answer = lock.withLock {
                _asked.append(asked)
                return _answer
            }
            return answer(asked)
        }
        var configuration: URLSessionConfiguration {
            let configuration = URLSessionConfiguration.ephemeral
            configuration.protocolClasses = [StubGitLab.self]
            return configuration
        }
        func client(token: String = "good") -> GitLabClient {
            GitLabClient(server: address, token: token, configuration: configuration)
        }
    }

    fileprivate static let lock = NSLock()
    nonisolated(unsafe) fileprivate static var servers: [String: Server] = [:]

    /// The system hands a request's body on as a stream.
    private static func body(of request: URLRequest) -> [String: JSONValue] {
        var data = request.httpBody ?? Data()
        if data.isEmpty, let stream = request.httpBodyStream {
            stream.open()
            defer { stream.close() }
            var buffer = [UInt8](repeating: 0, count: 4096)
            while case let count = stream.read(&buffer, maxLength: buffer.count), count > 0 { data.append(contentsOf: buffer[..<count]) }
        }
        return (try? JSONDecoder().decode([String: JSONValue].self, from: data)) ?? [:]
    }

    override class func canInit(with request: URLRequest) -> Bool { true }
    override class func canonicalRequest(for request: URLRequest) -> URLRequest { request }
    override func stopLoading() {}
    override func startLoading() {
        guard let url = request.url, let server = Self.lock.withLock({ Self.servers[url.host() ?? ""] }) else {
            client?.urlProtocol(self, didFailWithError: URLError(.cannotConnectToHost))
            return
        }
        let reply = server.reply(to: Asked(url: url, token: request.value(forHTTPHeaderField: "PRIVATE-TOKEN"),
                                           verb: request.httpMethod ?? "GET", body: Self.body(of: request)))
        if reply.hangsUp {
            client?.urlProtocol(self, didFailWithError: URLError(.networkConnectionLost))
            return
        }
        guard !reply.isSilent,
              let response = HTTPURLResponse(url: url, statusCode: reply.status, httpVersion: "HTTP/1.1", headerFields: reply.headers) else { return }
        client?.urlProtocol(self, didReceive: response, cacheStoragePolicy: .notAllowed)
        client?.urlProtocol(self, didLoad: Data(reply.body.utf8))
        client?.urlProtocolDidFinishLoading(self)
    }
}

/// The port's `tst_gitlab`, case for case.
@MainActor
struct GitLabClientTests {
    private static let today = TestSupport.day(2027, 1, 1)

    nonisolated private static func issue(_ id: Int, state: String = "opened", closed: String? = nil) -> String {
        #"{"id":\#(4000 + id),"iid":\#(id),"title":"Issue \#(id)","state":"\#(state)","closed_at":\#(closed.map { "\"\($0)\"" } ?? "null")}"#
    }

    private func failure<T>(_ work: () async throws -> T) async -> GitLabClient.Failure? {
        do {
            _ = try await work()
            return nil
        } catch {
            return error as? GitLabClient.Failure
        }
    }

    @Test(arguments: [
        ("https://gitlab.example.com/tools/planner", "https://gitlab.example.com", "tools/planner"),
        ("https://gitlab.example.com/a/b/planner/-/issues/42?x=1#note", "https://gitlab.example.com", "a/b/planner"),
        ("https://gitlab.example.com/tools/planner.git", "https://gitlab.example.com", "tools/planner"),
        (" gitlab.example.com/tools/planner/ ", "https://gitlab.example.com", "tools/planner"),
        ("http://localhost:8080/me/plan", "http://localhost:8080", "me/plan"),
        ("https://me:secret@gitlab.example.com/me/plan", "https://gitlab.example.com", "me/plan"),
        ("https://gitlab.example.com/tools", nil, nil),
        ("ssh://git@gitlab.example.com/tools/planner", nil, nil),
        ("", nil, nil),
    ] as [(String, String?, String?)])
    func addressesFromABrowser(text: String, server: String?, path: String?) {
        let address = GitLabClient.Address(text)
        #expect(address?.server == server)
        #expect(address?.path == path)
        #expect(address?.isUnencrypted ?? false == server?.hasPrefix("http:") ?? false)
    }

    @Test func aProjectIsFoundByItsPath() async throws {
        let server = StubGitLab.Server { _ in .init(body: #"{"id":7,"name":"Planner","path_with_namespace":"tools/planner"}"#) }
        let project = try await server.client(token: " token\n").project(at: "tools/planner")
        #expect(project == .init(id: "7", name: "Planner", path: "tools/planner"))
        #expect(server.asked[0].path == "/api/v4/projects/tools%2Fplanner")
        #expect(server.asked[0].token == "token")
    }

    /// Page after page; what's closed lately but not what only changed lately; and what's on the
    /// chart whether or not it's still in the choice.
    @Test func issuesArePagedAndCompleted() async throws {
        let server = StubGitLab.Server { asked in
            func list(_ issues: String...) -> String { "[" + issues.joined(separator: ",") + "]" }
            if asked["iids[]"] != nil { return .init(body: list(Self.issue(9, state: "closed", closed: "2026-03-01T00:00:00.000Z"))) }
            if asked["state"] == "closed" {
                return .init(body: list(Self.issue(5, state: "closed", closed: "2026-12-20T10:00:00.000Z"),
                                        Self.issue(6, state: "closed", closed: "2026-05-01T10:00:00.000+10:00")))
            }
            if asked["page"] == "1" { return .init(body: list(Self.issue(1), Self.issue(2)), headers: ["X-Next-Page": "2"]) }
            return .init(body: list(Self.issue(2), Self.issue(3)), headers: ["X-Next-Page": ""])
        }
        let fetched = try await server.client().issues(.init(label: "a+b & c"), in: "7", onChart: ["4001": "1", "4009": "9", "4010": "10"],
                                                       today: Self.today)
        #expect(fetched.issues.map(\.key) == ["#1", "#2", "#3", "#5", "#9"])
        #expect(fetched.notFound == ["4010"])
        #expect(server.asked.count == 4)
        #expect(server.asked[0]["labels"] == "a+b & c")
        #expect(server.asked[0].url.absoluteString.contains("labels=a%2Bb%20%26%20c"))
        #expect(server.asked[2]["updated_after"] == "2026-12-02T00:00:00Z")
        #expect(server.asked[3].values("iids[]").count == 2)
    }

    @Test func countsBeforeFetching() async throws {
        let server = StubGitLab.Server { .init(headers: ["X-Total": $0["state"] == "opened" ? "120" : "7"]) }
        #expect(try await server.client().count(.init(), in: "7", today: Self.today) == 127)
    }

    /// The token goes to the server it was given for and nowhere else.
    @Test func theTokenNeverFollowsARedirect() async throws {
        let server = StubGitLab.Server { _ in .init(status: 302, body: "", headers: ["Location": "https://elsewhere.example.com/api"]) }
        let refused = await failure { try await server.client(token: "sekrit").project(at: "a/b") }
        #expect(refused?.kind == .redirected)
        #expect(refused?.message.contains("elsewhere.example.com") == true && refused?.message.contains("sekrit") == false)
        #expect(server.asked.count == 1)

        // Within the server is a renamed project, and followed, but not round in circles.
        server.answers { $0.path.hasSuffix("/7") ? .init(body: #"{"id":7}"#) : .init(status: 301, body: "", headers: ["Location": "/api/v4/projects/7"]) }
        #expect(try await server.client().project(at: "a/b").id == "7")
        let before = server.asked.count
        server.answers { _ in .init(status: 301, body: "", headers: ["Location": "/api/v4/round"]) }
        #expect(await failure { try await server.client().project(at: "a/b") }?.kind == .redirected)
        #expect(server.asked.count == before + 4)
    }

    /// The system would follow one itself, header and all, unless told not to.
    @Test func theSystemIsToldNotToFollowRedirects() throws {
        let url = try #require(URL(string: "https://gitlab.example.com"))
        let session = URLSession(configuration: .ephemeral)
        let response = try #require(HTTPURLResponse(url: url, statusCode: 302, httpVersion: nil, headerFields: nil))
        nonisolated(unsafe) var followed: URLRequest?? = .none
        GitLabClient.RedirectRefuser().urlSession(session, task: session.dataTask(with: url), willPerformHTTPRedirection: response,
                                                  newRequest: URLRequest(url: url)) { followed = .some($0) }
        #expect(followed == .some(.none))
    }

    @Test(arguments: [
        (401, #"{"message":"401 Unauthorized"}"#, GitLabClient.Failure.Kind.signedOut, "expired"),
        (403, #"{"error":"insufficient_scope","scope":"api read_api"}"#, .forbidden, "api read_api"),
        (404, "{}", .notFound, "no such project"),
        (500, "<html>", .server, "500"),
        (200, "<html>", .unreadable, "as GitLab does"),
        (200, "{}", .unreadable, "as GitLab does"),
    ])
    func failuresSayWhat(status: Int, body: String, kind: GitLabClient.Failure.Kind, says: String) async {
        let server = StubGitLab.Server { _ in .init(status: status, body: body) }
        let failed = await failure { try await server.client().project(at: "a/b") }
        #expect(failed?.kind == kind)
        #expect(failed?.message.contains(says) == true)
    }

    /// Half passed off as everything would read as the rest not being found.
    @Test func halfAFetchIsNone() async {
        let server = StubGitLab.Server { asked in
            asked["page"] == "2" ? .init(status: 502, body: "") : .init(body: "[\(Self.issue(1))]", headers: ["X-Next-Page": "2"])
        }
        #expect(await failure { try await server.client().issues(.init(), in: "7", onChart: [:], today: Self.today) }?.kind == .server)
    }

    @Test func waitsWhenAskedTo() async throws {
        let server = StubGitLab.Server { _ in .init() }
        server.answers { [weak server] _ in
            server?.asked.count == 1 ? .init(status: 429, body: "", headers: ["Retry-After": "1"]) : .init()
        }
        var events: [GitLabClient.Event] = []
        _ = try await server.client().issues(.init(isEverything: true), in: "7", onChart: [:], today: Self.today) { events.append($0) }
        #expect(events == [.waiting(1), .fetched(0)])
        #expect(server.asked.count == 2)
    }

    @Test func cancellingStopsIt() async throws {
        let server = StubGitLab.Server { _ in .init(isSilent: true) }
        let task = Task { try await server.client().project(at: "a/b") }
        try await GitLabSyncTests.wait { !server.asked.isEmpty }
        task.cancel()
        await #expect(throws: CancellationError.self) { try await task.value }
    }
}

/// Connecting and refreshing, from the sheet's fields to the document.
@MainActor
struct GitLabSyncTests {
    /// A document, the tokens kept for it, and a server holding `issues` for a token of "good".
    private final class Bench {
        var project = ChartProject()
        var steps: [String] = []
        var tokens: [String: String] = [:]
        var amendments = HistoryAmendments()
        /// Puts back what was there before the last step, as undoing does.
        var undone: () -> Void = {}
        let server: StubGitLab.Server
        lazy var sync = GitLabSync(tokens: store, configuration: { [server] in server.configuration })

        init(_ issues: [JSONValue]) {
            server = StubGitLab.Server { _ in .init() }
            serve(issues)
        }

        func serve(_ issues: [JSONValue]) {
            server.answers { asked in
                guard asked.token == "good" else { return .init(status: 401, body: "{}") }
                guard asked.path.hasSuffix("/issues") else {
                    return .init(body: #"{"id":7,"name":"Planner","path_with_namespace":"tools/planner"}"#)
                }
                let numbers = asked.values("iids[]")
                let found = issues.filter { issue in
                    if !numbers.isEmpty { return numbers.contains(issue.object?["iid"]?.double.map { String(Int($0)) } ?? "") }
                    return asked["state"].map { issue.object?["state"]?.string == $0 } ?? true
                }
                let body = (try? JSONEncoder().encode(found)).map { String(decoding: $0, as: UTF8.self) } ?? ""
                return .init(body: body, headers: ["X-Total": String(found.count)])
            }
        }

        var store: TrackerTokens { TrackerTokens(load: { self.tokens[$0] }, save: { self.tokens[$1] = $0 }) }
        var host: GitLabHost {
            GitLabHost(project: { self.project }, apply: { project, name in
                guard project != self.project else { return }
                let amended = self.amendments.count, old = self.project
                self.undone = { self.project = self.amendments.applied(to: old, since: amended) }
                self.project = project
                self.steps.append(name)
            }, amend: { change in
                self.amendments.append(change)
                change(&self.project)
            })
        }

        func refresh() async throws {
            sync.refresh(on: host)
            try await GitLabSyncTests.wait { !self.sync.isRefreshing }
        }
    }

    fileprivate static func wait(_ until: () -> Bool) async throws {
        for _ in 0..<1000 where !until() { try await Task.sleep(for: .milliseconds(5)) }
        try #require(until())
    }

    private static func issues() throws -> [JSONValue] {
        try JSONDecoder().decode([JSONValue].self, from: Data(contentsOf: TestSupport.repositoryRoot.appendingPathComponent("samples/gitlab/issues.json")))
    }

    private static func renamed(_ issues: [JSONValue], _ index: Int, to title: String) -> [JSONValue] {
        var issues = issues
        var issue = issues[index].object ?? [:]
        issue["title"] = .string(title)
        issues[index] = .object(issue)
        return issues
    }

    /// From an address and a token to a plan on a new tab, in one undo step; then a refresh that
    /// finds nothing, one that finds a change, and one that finds a clash.
    @Test func connectsRefreshesAndSettles() async throws {
        var issues = try Self.issues()
        let bench = Bench(issues)
        let sync = bench.sync
        sync.beginConnecting(bench.project)
        let connecting = try #require(sync.connecting)
        #expect(!connecting.canGo)
        connecting.address = "http://\(bench.server.host)/tools/planner"
        connecting.token = "bad"
        #expect(!connecting.canGo) // until sending it unencrypted is agreed to
        connecting.allowsUnencrypted = true
        #expect(connecting.canGo)
        connecting.address = bench.server.address + "/tools/planner"
        #expect(!connecting.allowsUnencrypted)
        #expect(bench.server.asked.isEmpty)
        connecting.go()
        try await Self.wait { connecting.isError }
        #expect(connecting.status.contains("expired"))
        connecting.token = "good"
        connecting.go()
        try await Self.wait { connecting.count != nil }
        #expect(connecting.status.hasPrefix("7 issues"))
        #expect(bench.tokens.isEmpty) // not kept until it's used
        connecting.choice.isEverything = true // whatever today is
        connecting.choice.isEverything = false
        connecting.choice.isEverything = true
        #expect(!connecting.canGo) // counting again
        try await Self.wait { connecting.count != nil }
        connecting.go()
        try await Self.wait { connecting.ready != nil }
        #expect(bench.tokens == [bench.server.address: "good"])

        let ready = try #require(connecting.ready)
        #expect(ready.matches.isEmpty)
        sync.finishConnecting(ready, matching: false, on: bench.host)
        #expect(sync.connecting == nil)
        #expect(bench.steps == ["Connect to GitLab"])
        #expect(bench.project.sheets.count == 2)
        #expect(bench.project.sheet(withID: bench.project.activeSheetID)?.name == "Planner")
        #expect(sync.parts.first { $0.part == .added }?.count == 7)
        #expect(GitLabSync.refreshable(in: bench.project, sheet: bench.project.sheets[0].id).isEmpty)
        #expect(GitLabSync.refreshable(in: bench.project, sheet: bench.project.sheets[1].id).count == 1)
        // No token in the document.
        #expect(!String(decoding: try ChartFileFormat.encode(bench.project), as: UTF8.self).contains("good"))

        try await bench.refresh()
        #expect(sync.strip == .done && sync.parts.isEmpty)
        #expect(bench.steps.count == 1) // still unedited

        let title = try #require(issues[0].object?["title"]?.string)
        issues = Self.renamed(Self.renamed(issues, 0, to: "Theirs"), 1, to: "Renamed there")
        bench.serve(issues)
        var item = bench.project.activeChart.named(title)
        item.name = "Mine"
        bench.project.activeChart.update(item)
        try await bench.refresh()
        #expect(sync.parts.first { $0.part == .updated }?.count == 1)
        #expect(sync.parts.first { $0.part == .clashes }?.label == "1 clash")
        #expect(sync.selection(for: .clashes, in: bench.project)?.items == [item.id])

        let clash = try #require(sync.result.clashes.first)
        #expect(GitLab.text(clash.chart, of: clash.field, on: clash.sheet, in: bench.project, with: sync.fetched) == "Mine")
        #expect(GitLab.text(clash.gitlab, of: clash.field, on: clash.sheet, in: bench.project, with: sync.fetched) == "Theirs")
        sync.settle([0: true], on: bench.host)
        #expect(bench.project.activeChart.item(withID: item.id)?.name == "Theirs")
        #expect(sync.strip == nil)
        #expect(bench.steps == ["Connect to GitLab", "Refresh from GitLab", "Settle Clashes"])

        // Already connected: a second would add every issue twice.
        sync.beginConnecting(bench.project)
        let again = try #require(sync.connecting)
        again.address = bench.server.address + "/tools/planner"
        again.finishAddress()
        #expect(again.hasSavedToken)
        again.go()
        try await Self.wait { again.isError }
        #expect(again.status.contains("already connected"))
    }

    /// A chart from somebody else names a server: nothing goes there without a token given for
    /// it, and one that's refused is asked for again.
    @Test func refreshAsksForAToken() async throws {
        let bench = Bench(try Self.issues())
        let sync = bench.sync
        var connection = Connection(kind: GitLab.kind)
        connection.name = "Planner"
        connection.server = bench.server.address
        connection.project = "7"
        bench.project.connections = [connection]

        sync.refresh(on: bench.host)
        try await Self.wait { sync.tokenRequest != nil }
        #expect(sync.tokenRequest?.server == connection.server)
        sync.answerTokenRequest(nil)
        try await Self.wait { !sync.isRefreshing }
        #expect(sync.strip == nil)
        #expect(bench.server.asked.isEmpty)

        bench.tokens[connection.server] = "stale"
        sync.refresh(on: bench.host)
        try await Self.wait { sync.tokenRequest != nil }
        #expect(sync.tokenRequest?.reason.contains("expired") == true)
        #expect(bench.tokens[connection.server] == "stale")
        sync.answerTokenRequest(" good\n")
        try await Self.wait { !sync.isRefreshing }
        #expect(bench.tokens[connection.server] == "good")
        #expect(!bench.project.activeChart.items.isEmpty)

        // Cancelled, it leaves everything alone.
        let before = bench.project
        let asked = bench.server.asked.count
        bench.server.answers { _ in .init(isSilent: true) }
        sync.refresh(on: bench.host)
        try await Self.wait { bench.server.asked.count > asked }
        sync.cancel()
        try await Self.wait { !sync.isRefreshing }
        #expect(sync.strip == nil)
        #expect(bench.project == before)

        // An address a file made up goes nowhere.
        bench.project.connections[0].project = "7/../8"
        sync.refresh(on: bench.host)
        try await Self.wait { !sync.isRefreshing }
        guard case .failed = sync.strip else { return #expect(Bool(false), "it should have failed") }
        #expect(bench.server.asked.count == asked + 1)
    }

    // MARK: Sending changes back

    /// The server, with changes made to its issues as Community Edition makes them: one assignee
    /// kept, back-to-front dates refused, and nothing said about what a Guest may not change.
    nonisolated private final class Writable: @unchecked Sendable {
        private let lock = NSLock()
        private var _issues: [JSONValue]
        private var _isGuest = false
        private var _writer = "good"
        private var _losesAnswers = false
        private var _parents: [String: String]?
        private var _refusals = 0

        init(_ issues: [JSONValue]) { _issues = issues }
        var isGuest: Bool { get { lock.withLock { _isGuest } } set { lock.withLock { _isGuest = newValue } } }
        /// The token that may write.
        var writer: String { get { lock.withLock { _writer } } set { lock.withLock { _writer = newValue } } }

        /// What holds each task, by ID; nil for a server with no GraphQL.
        var parents: [String: String]? { get { lock.withLock { _parents } } set { lock.withLock { _parents = newValue } } }
        /// How many more changes of parent to answer as if the token had expired.
        var refusals: Int { get { lock.withLock { _refusals } } set { lock.withLock { _refusals = newValue } } }
        var count: Int { lock.withLock { _issues.count } }
        func append(_ issues: [JSONValue]) { lock.withLock { _issues += issues } }

        private func graph(_ asked: StubGitLab.Asked) -> StubGitLab.Reply {
            guard var held = parents else { return .init(status: 404, body: "{}") }
            let with = asked.body["variables"]?.object ?? [:]
            func number(_ id: JSONValue?) -> String { id?.string?.split(separator: "/").last.map(String.init) ?? "" }
            func item(_ id: String) -> JSONValue {
                let parent = held[id] ?? ""
                return .object(["id": .string("gid://gitlab/WorkItem/\(id)"), "widgets": .array([.object([
                    "parent": parent.isEmpty ? .null : .object(["id": .string("gid://gitlab/WorkItem/\(parent)")]),
                ])])])
            }
            if asked.body["query"]?.string?.hasPrefix("mutation") == true {
                if refusals > 0 {
                    refusals -= 1
                    return .init(status: 401, body: "{}")
                }
                let id = number(with["id"]), parent = number(with["parent"])
                let isTask = lock.withLock { _issues }.contains {
                    $0.object?["id"] == .integer(Int64(parent) ?? 0) && $0.object?["issue_type"]?.string == "task"
                }
                guard !isTask else {
                    return .init(body: ##"{"data":{"workItemUpdate":{"errors":["#9 cannot be added: it's not allowed to add this type of parent item"],"workItem":null}}}"##)
                }
                held[id] = parent
                parents = held
                return .init(body: Self.text(.object(["data": .object(["workItemUpdate": .object(["errors": .array([]), "workItem": item(id)])])])))
            }
            let found = JSONValue.array((with["ids"]?.array ?? []).map { item(number($0)) })
            return .init(body: Self.text(.object(["data": .object(["projects": .object(["nodes": .array([.object(["workItems": .object(["nodes": found])])])])])])))
        }

        /// To a create, having done it.
        var losesAnswers: Bool { get { lock.withLock { _losesAnswers } } set { lock.withLock { _losesAnswers = newValue } } }

        func issue(_ number: Int) -> [String: JSONValue] {
            lock.withLock { _issues.compactMap(\.object).first { $0["iid"] == .integer(Int64(number)) } ?? [:] }
        }
        func change(_ number: Int, _ fields: [String: JSONValue]) {
            lock.withLock {
                for index in _issues.indices where _issues[index].object?["iid"] == .integer(Int64(number)) {
                    _issues[index] = .object((_issues[index].object ?? [:]).merging(fields) { $1 })
                }
            }
        }

        private static func text(_ value: JSONValue) -> String {
            (try? JSONEncoder().encode(value)).map { String(decoding: $0, as: UTF8.self) } ?? ""
        }

        func answer(_ asked: StubGitLab.Asked) -> StubGitLab.Reply {
            guard asked.token == "good" || asked.token == writer else { return .init(status: 401, body: "{}") }
            if asked.path.hasSuffix("/metadata") { return .init(body: #"{"version":"19.5.11","enterprise":false}"#) }
            if asked.path == "/api/graphql" { return graph(asked) }
            if asked.path.hasSuffix("/issues"), asked.verb == "POST" {
                let number = Int64((lock.withLock { _issues.compactMap { $0.object?["iid"]?.double } }.max() ?? 0) + 1)
                var made = asked.body.filter { ["title", "start_date", "due_date", "issue_type"].contains($0.key) }
                made["id"] = .integer(5000 + number)
                made["iid"] = .integer(number)
                made["state"] = .string("opened")
                lock.withLock { _issues.append(.object(made)) }
                return losesAnswers ? .init(hangsUp: true) : .init(status: 201, body: Self.text(.object(made)))
            }
            if asked.path.hasSuffix("/issues") {
                let numbers = asked.values("iids[]")
                let all = lock.withLock { _issues }.filter { issue in
                    asked["search"].map { issue.object?["title"]?.string?.contains($0) == true } ?? true
                }
                return .init(body: Self.text(.array(all.filter {
                    numbers.isEmpty || numbers.contains(String(Int($0.object?["iid"]?.double ?? 0)))
                })))
            }
            let number = Int(asked.url.lastPathComponent) ?? 0
            guard !issue(number).isEmpty else { return .init(status: 404, body: "{}") }
            if asked.verb == "PUT" {
                guard asked.token == writer else { return .init(status: 403, body: #"{"error":"insufficient_scope","scope":"api"}"#) }
                var set = asked.body.filter { $0.key == "title" || (!isGuest && ["start_date", "due_date"].contains($0.key)) }
                let after = issue(number).merging(set) { $1 }
                if let start = after["start_date"]?.string, let due = after["due_date"]?.string, due < start {
                    return .init(status: 400, body: #"{"message":{"due_date":["must be greater than or equal to start date"]}}"#)
                }
                if let event = asked.body["state_event"]?.string { set["state"] = .string(event == "close" ? "closed" : "opened") }
                if let ids = asked.body["assignee_ids"]?.array, !isGuest {
                    set["assignees"] = .array(ids.prefix(1).map { .object(["id": $0, "name": .string("Somebody")]) })
                }
                change(number, set)
            }
            return .init(body: Self.text(.object(issue(number))))
        }
    }

    /// A bench connected to what `gitlab` holds.
    private static func connected(to gitlab: Writable) throws -> Bench {
        let bench = Bench([])
        bench.server.answers { gitlab.answer($0) }
        var connection = Connection(kind: GitLab.kind)
        connection.name = "Planner"
        connection.server = bench.server.address
        connection.project = "7"
        connection.options = ["issues": .string("all")] // whatever today is
        bench.tokens[connection.server] = "good"
        _ = GitLab.connect(&bench.project, to: connection, title: "Planner", with: GitLab.Fetched(json: try issues()), matches: [],
                           today: TestSupport.day(2027, 1, 1))
        return bench
    }

    /// Reviews, letting `look` at the sheet before what's ticked is sent, and waits for the end.
    private static func review(_ bench: Bench, _ look: (GitLabReviewing) -> Void = { _ in }) async throws {
        let sync = bench.sync
        sync.review(on: bench.host)
        try await wait { sync.reviewing != nil || !sync.isRefreshing }
        if let reviewing = sync.reviewing {
            #expect(sync.strip == nil) // nothing's running while the person decides
            look(reviewing)
            sync.answerReview(reviewing.chosen)
        }
        try await wait { !sync.isRefreshing || sync.tokenRequest != nil }
    }

    private static func edit(_ bench: Bench, _ key: String, _ change: (inout GanttItem) -> Void) {
        var project = bench.project
        var item = project.activeChart.items.first { $0.external?.key == key }!
        change(&item)
        project.activeChart.update(item)
        project.activeChart.settleDerivedFields()
        bench.host.apply(project, "Edit")
    }

    private static func item(_ bench: Bench, _ key: String) -> GanttItem {
        bench.project.activeChart.items.first { $0.external?.key == key }!
    }

    private static func pending(_ bench: Bench, _ key: String) -> [GitLab.Field] {
        GitLab.pending(in: bench.project, sheet: bench.project.activeSheetID, item: item(bench, key).id).map(\.field)
    }

    private static func writes(_ bench: Bench) -> [StubGitLab.Asked] { bench.server.asked.filter { $0.verb != "GET" } }

    /// What's ticked is sent, one request an issue, holding only what changed; and then the two
    /// sides agree, whatever is undone.
    @Test func reviewsAndPushes() async throws {
        let gitlab = Writable(try Self.issues())
        let bench = try Self.connected(to: gitlab)
        Self.edit(bench, "#2") { $0.percentComplete = 40 }
        let start = Self.item(bench, "#1").startDay
        Self.edit(bench, "#1") {
            $0.startDay -= 14 // due before GitLab's start: both or neither
            $0.name = "Mine"
        }
        let steps = bench.steps.count
        try await Self.review(bench) { reviewing in
            #expect(reviewing.sendTitle == "Update 1 Issue")
            #expect(reviewing.chosen.offers.count == 3) // reopening isn't ticked
            #expect(reviewing.review.offers.contains { $0.label == "Reopen #2" })
            #expect(reviewing.title(of: reviewing.review.groups[0]) == "#1  Mine")
            reviewing.tickAll(true)
            #expect(reviewing.sendTitle == "Update 2 Issues")
            reviewing.tick(reviewing.review.groups[1], false)
            #expect(Self.writes(bench).isEmpty)
        }
        #expect(Self.writes(bench).count == 1)
        #expect(Self.writes(bench).first?.body.keys.sorted() == ["due_date", "start_date", "title"])
        #expect(gitlab.issue(1)["title"] == .string("Mine"))
        #expect(bench.sync.parts.map(\.label) == ["1 sent"] && bench.sync.reasons.isEmpty)
        #expect(bench.steps.count == steps) // not an edit to undo
        #expect(Self.pending(bench, "#1").isEmpty)
        #expect(Self.pending(bench, "#2") == [.state])

        // Refreshing after it finds nothing.
        let before = bench.project
        try await bench.refresh()
        #expect(bench.sync.strip == .done && bench.sync.parts.isEmpty && !bench.sync.isPush)
        #expect(bench.project == before)

        // Undone past the push, the old dates are the person's change, not GitLab's news.
        bench.undone()
        #expect(Self.item(bench, "#1").startDay == start)
        #expect(Self.pending(bench, "#1") == [.title, .start, .due])
        try await bench.refresh()
        #expect(bench.sync.parts.isEmpty)
        #expect(Self.item(bench, "#1").startDay == start)
    }

    /// Changed there since it was last refreshed: that field isn't sent, and the rest is.
    @Test func aPushNeverOverwrites() async throws {
        let gitlab = Writable(try Self.issues())
        let bench = try Self.connected(to: gitlab)
        Self.edit(bench, "#1") {
            $0.name = "Mine"
            $0.workDays = ($0.workDays ?? 5) + 1
        }
        Self.edit(bench, "#2") { $0.name = "Same" }
        gitlab.change(1, ["title": .string("Theirs")])
        gitlab.change(2, ["title": .string("Same")])
        try await Self.review(bench)
        #expect(Self.writes(bench).map { $0.body.keys.sorted() } == [["due_date"]])
        #expect(gitlab.issue(1)["title"] == .string("Theirs"))
        #expect(bench.sync.parts.map(\.label) == ["1 sent", "1 clash"])
        #expect(Self.item(bench, "#1").name == "Mine")
        #expect(Self.pending(bench, "#2").isEmpty)
    }

    /// One failing doesn't stop the rest, and each says why.
    @Test func aPushSaysWhatDidntGo() async throws {
        let gitlab = Writable(try Self.issues())
        let bench = try Self.connected(to: gitlab)
        Self.edit(bench, "#1") {
            $0.name = "Mine"
            $0.workDays = ($0.workDays ?? 5) + 1
        }
        Self.edit(bench, "#2") { $0.name = "Also mine" }
        // A Guest's dates are dropped, and it answers 200.
        gitlab.isGuest = true
        try await Self.review(bench)
        #expect(bench.sync.parts.map(\.label) == ["2 sent", "1 not sent"])
        #expect(bench.sync.reasons == ["#1: GitLab didn’t take the due date. The token’s role may not be allowed to change it."])
        #expect(Self.pending(bench, "#1") == [.due])

        // Refused for what it says, and the next still goes.
        gitlab.isGuest = false
        Self.edit(bench, "#2") { $0.name = "Again" }
        bench.server.answers { asked in
            asked.verb == "PUT" && asked.path.hasSuffix("/1") ? .init(status: 400, body: #"{"message":{"due_date":["must be later"]}}"#) : gitlab.answer(asked)
        }
        try await Self.review(bench)
        #expect(bench.sync.reasons == ["#1: GitLab refused the change: due date must be later."])
        #expect(gitlab.issue(2)["title"] == .string("Again"))

        // The number is the file's word: what it stands for is the ID.
        let id = gitlab.issue(1)["id"]!
        gitlab.change(1, ["id": .integer(999)])
        var before = Self.writes(bench).count
        try await Self.review(bench)
        #expect(Self.writes(bench).count == before)
        #expect(bench.sync.reasons == ["#1: #1 is something else in GitLab now. Refresh first."])

        // A redirect isn't followed with a change, and the server going away ends it.
        gitlab.change(1, ["id": id])
        Self.edit(bench, "#2") { $0.name = "Once more" }
        bench.server.answers { asked in
            asked.verb == "PUT" ? .init(status: 307, body: "", headers: ["Location": "/api/v4/projects/7/issues/3"]) : gitlab.answer(asked)
        }
        before = Self.writes(bench).count
        try await Self.review(bench)
        #expect(Self.writes(bench).count == before + 1)
        #expect(bench.sync.parts.map(\.label) == ["2 not sent"])
        #expect(bench.sync.reasons.last == "#2: Not tried.")
    }

    /// A token that can only read is replaced, without losing what was ticked.
    @Test func aPushAsksForATokenThatCanWrite() async throws {
        let gitlab = Writable(try Self.issues())
        gitlab.writer = "writes"
        let bench = try Self.connected(to: gitlab)
        Self.edit(bench, "#1") {
            $0.name = "Mine"
            $0.startDay -= 7
        }
        gitlab.change(1, ["start_date": .string("2026-12-01")])
        try await Self.review(bench)
        #expect(bench.sync.tokenRequest?.reason.contains("api scope") == true)
        bench.sync.answerTokenRequest("writes")
        try await Self.wait { !bench.sync.isRefreshing }
        #expect(gitlab.issue(1)["title"] == .string("Mine"))
        // Tried twice, the clash is still listed once.
        #expect(bench.sync.parts.map(\.label) == ["1 sent", "1 clash"])

        // Cancelling the review sends nothing and says nothing.
        let writes = Self.writes(bench).count
        Self.edit(bench, "#2") { $0.name = "Not sent" }
        bench.sync.review(on: bench.host)
        try await Self.wait { bench.sync.reviewing != nil }
        bench.sync.answerReview(nil)
        try await Self.wait { !bench.sync.isRefreshing }
        #expect(bench.sync.strip == nil && Self.writes(bench).count == writes)

        // Nothing left: it says so, and asks the server nothing.
        bench.project.connections = []
        let asked = bench.server.asked.count
        bench.sync.review(on: bench.host)
        #expect(!bench.sync.isRefreshing && bench.sync.isPush && bench.sync.parts.isEmpty && bench.sync.strip == .done)
        #expect(bench.server.asked.count == asked)
    }

    /// A task with no issue is given one, and stands for it from then on, whatever is undone.
    @Test func createsIssues() async throws {
        let gitlab = Writable(try Self.issues())
        let bench = try Self.connected(to: gitlab)
        let sync = bench.sync
        func add(_ name: String) {
            var project = bench.project
            let day = GitLabTests.day("2027-01-11", in: project.activeChart)
            project.activeChart.items.append(GanttItem(kind: .task, name: name, row: 30, startDay: day, durationDays: 5))
            project.activeChart.settleDerivedFields()
            bench.host.apply(project, "Add Task")
        }
        func task(_ name: String) -> GanttItem { bench.project.activeChart.named(name) }
        func posts() -> Int { bench.server.asked.filter { $0.verb == "POST" }.count }
        add("New one")
        Self.edit(bench, "#1") { $0.name = "Mine" }
        try await Self.review(bench) { reviewing in
            #expect(reviewing.sendTitle == "Update 1 Issue") // never ticked to begin with
            reviewing.tickAllDrafts(true)
            #expect(reviewing.sendTitle == "Update 1 Issue and Create 1")
        }
        #expect(Self.writes(bench).map(\.verb) == ["PUT", "POST"])
        #expect(Self.writes(bench).last?.body["due_date"] == .string("2027-01-15"))
        #expect(sync.parts.map(\.label) == ["1 sent", "1 created"] && sync.reasons.isEmpty)
        #expect(task("New one").external?.key == "#8")
        let before = bench.project
        try await bench.refresh()
        #expect(sync.parts.isEmpty && bench.project == before)
        bench.undone() // the rename, past the push
        #expect(task("New one").external?.key == "#8")

        // Made, but the answer was lost: asked for once, and not again until it's settled.
        add("Lost one")
        gitlab.losesAnswers = true
        func onlyNew(_ reviewing: GitLabReviewing) {
            reviewing.tickAll(false)
            #expect(!reviewing.isAnythingChosen)
            reviewing.tickAllDrafts(true)
            #expect(reviewing.sendTitle == "Create 1 Issue")
        }
        try await Self.review(bench, onlyNew)
        #expect(posts() == 2)
        #expect(sync.reasons.first?.contains("may or may not have been made") == true)
        #expect(task("Lost one").external == nil)
        gitlab.losesAnswers = false
        try await Self.review(bench, onlyNew)
        #expect(posts() == 2)
        #expect(sync.reasons.first?.hasPrefix("Lost one: GitLab was given an issue with this name in the last day (#9)") == true)

        // The next refresh offers to match them, and adds no second task.
        let count = bench.project.activeChart.items.count, steps = bench.steps.count
        sync.refresh(on: bench.host)
        try await Self.wait { sync.matchRequest != nil }
        #expect(sync.strip == nil)
        let matches = try #require(sync.matchRequest?.matches)
        #expect(matches.map(\.issue.key) == ["#9"])
        sync.answerMatches(matches)
        try await Self.wait { !sync.isRefreshing }
        #expect(bench.project.activeChart.items.count == count && bench.steps.count == steps + 1)
        #expect(task("Lost one").external?.key == "#9")
        #expect(Self.pending(bench, "#9").isEmpty)

        // Stopped while one is being made, it says so.
        add("Cancelled one")
        bench.server.answers { $0.verb == "POST" ? .init(isSilent: true) : gitlab.answer($0) }
        sync.review(on: bench.host)
        try await Self.wait { sync.reviewing != nil }
        let reviewing = try #require(sync.reviewing)
        onlyNew(reviewing)
        sync.answerReview(reviewing.chosen)
        try await Self.wait { posts() == 3 }
        sync.cancel()
        try await Self.wait { !sync.isRefreshing }
        #expect(sync.reasons == ["Cancelled one: Stopped while its issue was being made, so it may or may not have been. Refresh to see."])
    }

    /// While a list is open there are outlines where GitLab has each thing, and only then.
    @Test func outlinesWhileListsAreOpen() async throws {
        let gitlab = Writable(try Self.issues())
        let bench = try Self.connected(to: gitlab)
        let sync = bench.sync
        let one = Self.item(bench, "#1")
        func shown() -> [GitLab.Outline] { sync.outlines(in: bench.project) }
        Self.edit(bench, "#1") { $0.startDay += 14 }
        #expect(shown().isEmpty)
        try await Self.review(bench) { reviewing in
            #expect(shown().map(\.item) == [one.id])
            #expect(shown().first?.start == one.startDay && shown().first?.isGoing == true)
            reviewing.tickAll(false)
            #expect(shown().isEmpty)
            reviewing.tick(reviewing.review.offers, true)
            #expect(shown().count == 1)
        }
        #expect(shown().isEmpty) // sent

        // The same thing moved in both places.
        gitlab.change(1, ["due_date": .string(bench.project.activeChart.calendarDay(Int(one.startDay) + 30))])
        Self.edit(bench, "#1") { $0.startDay = one.startDay + 7 }
        try await bench.refresh()
        #expect(sync.result.clashes.map(\.field) == [.due])
        #expect(shown().isEmpty)
        sync.isSettling = true
        // Only its due date is at issue.
        #expect(shown() == [GitLab.Outline(sheet: bench.project.activeSheetID, item: one.id, start: one.startDay + 14, finish: one.startDay + 31)])
        sync.settle([:], on: bench.host)
        #expect(shown().isEmpty)
    }

    /// What holds what, asked for with the issues, and changed from the chart.
    @Test func nestsAndMovesTasks() async throws {
        let gitlab = Writable(try Self.issues())
        let bench = try Self.connected(to: gitlab)
        let sync = bench.sync
        let (tasks, parents) = try GitLabTests.tasks()
        gitlab.append(tasks)
        func item(_ key: String) -> GanttItem { Self.item(bench, key) }
        func mutations() -> Int { bench.server.asked.filter { $0.body["query"]?.string?.hasPrefix("mutation") == true }.count }

        // A server that won't say what holds what still brings the rest.
        try await bench.refresh()
        #expect(sync.parts.map(\.label) == ["4 added"])
        #expect(item("#11").parentID == nil)
        gitlab.parents = parents
        try await bench.refresh()
        #expect(sync.parts.map(\.label) == ["2 updated"])
        let one = item("#1").id
        #expect(item("#11").parentID == one && item("#1").kind == .summary)
        try await bench.refresh()
        #expect(sync.parts.isEmpty)

        // Taken out and renamed: two requests, and both kept.
        Self.edit(bench, "#12") {
            $0.parentID = nil
            $0.name = "Write it well"
        }
        try await Self.review(bench) { #expect($0.sendTitle == "Update 1 Issue") }
        #expect(sync.parts.map(\.label) == ["1 sent"] && sync.reasons.isEmpty)
        #expect(gitlab.parents?["4302"] == "" && gitlab.issue(12)["title"]?.string == "Write it well")
        #expect(mutations() == 1)
        try await bench.refresh()
        #expect(sync.parts.isEmpty)

        // Moved there since: not overwritten.
        Self.edit(bench, "#12") { $0.parentID = one }
        gitlab.parents?["4302"] = "4203"
        try await Self.review(bench)
        #expect(sync.parts.map(\.label) == ["1 clash"])
        #expect(mutations() == 1)
        gitlab.parents?["4302"] = ""

        // One drawn in an issue is made as its task, then put in it; and only once, though the
        // token gives out in between.
        var project = bench.project
        var test = GanttItem(kind: .task, name: "Test it", row: 60, startDay: GitLabTests.day("2027-01-13", in: project.activeChart), durationDays: 2)
        test.parentID = one
        project.activeChart.items.append(test)
        project.activeChart.settleDerivedFields()
        bench.host.apply(project, "Add Task")
        gitlab.refusals = 1
        let before = gitlab.count
        try await Self.review(bench) { $0.tickAllDrafts(true) }
        try await Self.wait { sync.tokenRequest != nil }
        sync.answerTokenRequest("good")
        try await Self.wait { !sync.isRefreshing }
        #expect(gitlab.count == before + 1)
        #expect(sync.parts.contains { $0.label == "1 created" } && sync.reasons.isEmpty)
        let made = try #require(bench.project.activeChart.named("Test it").external)
        #expect(gitlab.parents?[made.id] == "4201")
        #expect(gitlab.issue(Int(made.key.dropFirst()) ?? 0)["issue_type"]?.string == "task")
        #expect(Self.pending(bench, made.key).isEmpty)
        try await bench.refresh()
        #expect(sync.parts.isEmpty)

        // Refused, for a reason GitLab gives with a 200: said, and offered again.
        gitlab.change(3, ["issue_type": .string("task")])
        Self.edit(bench, "#3") { $0.kind = .summary }
        Self.edit(bench, "#11") { $0.parentID = item("#3").id }
        try await Self.review(bench)
        #expect(sync.reasons.contains { $0.contains("not allowed to add this type") })
        #expect(item("#11").external?.synced["parent"] == .string("4201"))
    }
}
