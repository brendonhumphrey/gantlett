import Foundation
import Observation

/// Where trackers' tokens are kept: the Keychain, or memory in a test, so
/// that tests never touch the person's own.
struct TrackerTokens {
    var load: (_ server: String) -> String?
    var save: (_ token: String, _ server: String) throws -> Void

    static let keychain = TrackerTokens(load: { KeychainStore.load(.trackerToken(for: $0)) },
                                        save: { try KeychainStore.save($0, as: .trackerToken(for: $1)) })
}

/// The document a refresh changes: as it is when asked, and one undo step
/// each time it's changed.
struct GitLabHost {
    var project: () -> ChartProject
    var apply: (_ project: ChartProject, _ actionName: String) -> Void
    /// Changes it and every state in its undo history, with no step of its
    /// own (`HistoryAmendments`).
    var amend: (_ change: @escaping (inout ChartProject) -> Void) -> Void
}

/// The Connect to GitLab sheet's state: a project's address and a token,
/// then which of its issues, with how many that is before any are fetched.
/// The chart isn't touched here.
@Observable
final class GitLabConnecting: Identifiable {
    /// What was read, ready to go on the chart.
    struct Ready {
        var connection: Connection
        var title: String
        var fetched: GitLab.Fetched
        /// Drawn before the tracker existed, perhaps: offered, never assumed.
        var matches: [GitLab.NameMatch]
    }

    var address = "" { didSet { if address != oldValue { startOver() } } }
    var token = "" { didSet { if token != oldValue { startOver() } } }
    /// Agreed to send the token where it could be read on the way.
    var allowsUnencrypted = false
    var choice = GitLabClient.Choice() { didSet { if choice != oldValue { recount(after: .milliseconds(500)) } } }
    var groupsByMilestone = true

    private(set) var found: Connection?
    private(set) var title = ""
    private(set) var count: Int?
    private(set) var isBusy = false
    private(set) var status = ""
    private(set) var isError = false
    private(set) var ready: Ready?

    private let project: ChartProject
    private let tokens: TrackerTokens
    private let configuration: () -> URLSessionConfiguration
    private var savedToken: (server: String, token: String?)?
    private var task: Task<Void, Never>?

    init(project: ChartProject, tokens: TrackerTokens, configuration: @escaping () -> URLSessionConfiguration = { .ephemeral }) {
        self.project = project
        self.tokens = tokens
        self.configuration = configuration
    }

    var parsed: GitLabClient.Address? { GitLabClient.Address(address) }
    var hasSavedToken: Bool { savedToken?.token != nil && savedToken?.server == parsed?.server }

    /// Read only once the address is finished, since it can ask the person
    /// to unlock the Keychain.
    func finishAddress() {
        guard let server = parsed?.server, savedToken?.server != server else { return }
        savedToken = (server, tokens.load(server))
    }

    var canGo: Bool {
        guard !isBusy, let parsed, !token.trimmingCharacters(in: .whitespaces).isEmpty || hasSavedToken,
              !parsed.isUnencrypted || allowsUnencrypted else { return false }
        guard found != nil else { return true }
        return count.map { $0 > 0 && $0 <= GitLabClient.mostIssues } ?? false
    }

    /// Where GitLab makes a token that can only read.
    var tokenPage: URL? {
        parsed.flatMap { URL(string: "\($0.server)/-/user_settings/personal_access_tokens?name=Gantlett&scopes=read_api") }
    }

    /// Finds the project, or, once that's done, fetches its issues.
    func go() {
        guard canGo, let parsed else { return }
        if let found { fetch(found) } else { find(parsed) }
    }

    func cancel() { task?.cancel() }

    /// A project found with one address or token says nothing about another.
    private func startOver() {
        task?.cancel()
        found = nil
        count = nil
        ready = nil
        isBusy = false
        say("")
        if savedToken?.server != parsed?.server { allowsUnencrypted = false }
    }

    private func say(_ text: String, isError: Bool = false) {
        status = text
        self.isError = isError
    }

    private func client(for server: String) -> GitLabClient {
        let typed = token.trimmingCharacters(in: .whitespacesAndNewlines)
        return GitLabClient(server: server, token: typed.isEmpty ? savedToken?.token ?? "" : typed, configuration: configuration())
    }

    /// Runs one conversation with the server, in place of any before it.
    private func run(_ work: @escaping () async throws -> Void) {
        task?.cancel()
        task = Task {
            do {
                try await work()
            } catch {
                guard !Task.isCancelled else { return }
                isBusy = false
                say(error.localizedDescription, isError: true)
            }
        }
    }

    private func find(_ address: GitLabClient.Address) {
        isBusy = true
        say("Looking for the project…")
        run { [self] in
            let project = try await client(for: address.server).project(at: address.path)
            try Task.checkCancellation()
            isBusy = false
            var connection = Connection(kind: GitLab.kind)
            connection.server = address.server
            connection.project = project.id
            connection.projectPath = project.path
            connection.name = "\(project.name) on \(address.host)"
            if let old = GitLab.existing(like: connection, in: self.project), GitLab.isInUse(old.id, in: self.project) {
                return say("This document is already connected to \(connection.name). Refresh it from the File menu instead.", isError: true)
            }
            title = project.name
            found = connection
            recount(after: .zero)
        }
    }

    private func recount(after delay: Duration) {
        guard let found else { return }
        count = nil
        say("Counting…")
        run { [self] in
            try await Task.sleep(for: delay)
            let count = try await client(for: found.server).count(choice, in: found.project, today: .now)
            try Task.checkCancellation()
            self.count = count
            switch count {
            case 0: say("No issues match.")
            case 1: say("1 issue will become a task on a new tab.")
            case ...GitLabClient.mostIssues: say("\(count.formatted()) issues will become tasks on a new tab.")
            default: say("That’s more than \(GitLabClient.mostIssues.formatted()) issues. Choose a label or milestone to bring in fewer.", isError: true)
            }
        }
    }

    private func fetch(_ found: Connection) {
        isBusy = true
        var connection = found
        connection.options = choice.options
        if !groupsByMilestone { connection.options["groupBy"] = .string("nothing") }
        run { [self] in
            let fetched = try await client(for: connection.server).issues(choice, in: connection.project, onChart: [:], today: .now) { [weak self] event in
                self?.say(GitLabSync.text(for: event))
            }
            try Task.checkCancellation()
            // Kept only now that it's known to work.
            let typed = token.trimmingCharacters(in: .whitespacesAndNewlines)
            if !typed.isEmpty {
                do {
                    try tokens.save(typed, connection.server)
                } catch {
                    throw GitLabClient.Failure(kind: .unreachable, message: "The token couldn’t be saved in the Keychain. \(error.localizedDescription)")
                }
            }
            var trial = project
            trial.connections.append(connection)
            isBusy = false
            say("")
            ready = Ready(connection: connection, title: title, fetched: fetched,
                          matches: GitLab.nameMatches(in: trial, connection: connection.id, with: fetched))
        }
    }
}

/// The Review Changes sheet's state: what the chart has changed since the
/// two sides last agreed, and what of it is ticked to send.
@Observable
final class GitLabReviewing: Identifiable {
    let project: ChartProject
    let connection: Connection
    let review: GitLab.Review
    var ticked: Set<GitLab.Offer.ID>
    /// The tasks to make issues from.
    var tickedDrafts: Set<GitLab.Draft.ID> = []
    fileprivate let answer: CheckedContinuation<Chosen?, Never>

    /// What's to be sent.
    struct Chosen {
        var offers: [GitLab.Offer]
        var drafts: [GitLab.Draft] = []
    }

    fileprivate init(project: ChartProject, connection: Connection, review: GitLab.Review,
                     answer: CheckedContinuation<Chosen?, Never>) {
        self.project = project
        self.connection = connection
        self.review = review
        self.answer = answer
        ticked = Set(review.offers.filter(\.isTicked).map(\.id))
    }

    var chosen: Chosen {
        Chosen(offers: review.offers.filter { ticked.contains($0.id) }, drafts: review.drafts.filter { tickedDrafts.contains($0.id) })
    }

    var isAnythingChosen: Bool { !ticked.isEmpty || !tickedDrafts.isEmpty }

    func tickAll(_ isTicked: Bool) {
        ticked = isTicked ? Set(review.offers.map(\.id)) : []
        tickAllDrafts(isTicked)
    }

    func tickAllDrafts(_ isTicked: Bool) { tickedDrafts = isTicked ? Set(review.drafts.map(\.id)) : [] }

    func isTicked(_ offers: [GitLab.Offer]) -> Bool { offers.allSatisfy { ticked.contains($0.id) } }

    func tick(_ offers: [GitLab.Offer], _ isTicked: Bool) {
        let ids = offers.map(\.id)
        if isTicked { ticked.formUnion(ids) } else { ticked.subtract(ids) }
    }

    /// What a thing is called at the head of its changes.
    func title(of offers: [GitLab.Offer]) -> String {
        guard let first = offers.first else { return "" }
        let name = project.sheet(withID: first.sheet)?.chart.item(withID: first.item)?.name ?? ""
        return first.reference.key.isEmpty ? name : "\(first.reference.key)  \(name)"
    }

    /// Exactly what the button will do.
    var sendTitle: String {
        let groups = GitLab.grouped(chosen.offers).compactMap(\.first)
        let issues = groups.filter { !$0.isMilestone }.count
        // A milestone's name and its due date are two objects, but one thing.
        let milestones = Set(groups.filter(\.isMilestone).map(\.reference.id)).count
        var parts: [String] = []
        if issues > 0 { parts.append(issues == 1 ? "1 Issue" : "\(issues) Issues") }
        if milestones > 0 { parts.append(milestones == 1 ? "1 Milestone" : "\(milestones) Milestones") }
        let made = tickedDrafts.count
        guard !parts.isEmpty else { return made == 0 ? "Update" : made == 1 ? "Create 1 Issue" : "Create \(made) Issues" }
        return "Update " + parts.joined(separator: " and ") + (made == 0 ? "" : " and Create \(made)")
    }
}

/// Connecting a document to GitLab and refreshing it, and what the strip
/// above the canvas says of how that's going and what it did. One to a
/// window; the port's `ui/GitLabSync`.
///
/// Only connecting, refreshing, and reviewing reach a server, and only what's
/// ticked in a review is ever written there. The document stays usable
/// while one runs, and what comes back is settled against it as it is then,
/// as one undo step.
@Observable
final class GitLabSync {
    /// A thing the strip counts, each of which selects its tasks.
    enum Part: String, CaseIterable, Identifiable {
        case sent, created, notSent, updated, added, clashes, notFound, moved, backToFront
        var id: Self { self }

        func label(_ count: Int) -> String {
            switch self {
            case .sent: "\(count) sent"
            case .created: "\(count) created"
            case .notSent: "\(count) not sent"
            case .updated: "\(count) updated"
            case .added: "\(count) added"
            case .clashes: count == 1 ? "1 clash" : "\(count) clashes"
            case .notFound: "\(count) not found"
            case .moved: "\(count) moved to another project"
            case .backToFront: "\(count) due before starting"
            }
        }
    }

    struct Tally: Equatable, Identifiable {
        var part: Part
        var count: Int
        var id: Part { part }
        var label: String { part.label(count) }
    }

    /// What the strip above the canvas shows, if anything.
    enum Strip: Equatable {
        case running(String)
        case failed(String)
        case done
    }

    /// The person is asked for a token: which server it's for, and why.
    struct TokenRequest: Identifiable {
        let id = UUID()
        var server: String
        var reason: String
        fileprivate var answer: CheckedContinuation<String?, Never>
    }

    private(set) var strip: Strip?
    private(set) var result = GitLab.Result()
    private(set) var fetched = GitLab.Fetched()
    private(set) var tokenRequest: TokenRequest?
    /// The Connect sheet, while it's open.
    var connecting: GitLabConnecting?
    /// The clash list, while it's open.
    var isSettling = false
    /// The person is asked whether tasks named like issues about to be added
    /// are those issues.
    struct MatchRequest: Identifiable {
        let id = UUID()
        var matches: [GitLab.NameMatch]
        fileprivate var answer: CheckedContinuation<[GitLab.NameMatch]?, Never>
    }

    private(set) var matchRequest: MatchRequest?
    /// The review, while it's open.
    private(set) var reviewing: GitLabReviewing?

    /// Whether what the strip says is of a push.
    private(set) var isPush = false
    private var sent: [UUID] = []
    private var created: [UUID] = []
    private var notSent: [UUID] = []
    private var failures: [(key: String, why: String)] = []

    private let tokens: TrackerTokens
    private let configuration: () -> URLSessionConfiguration
    private var task: Task<Void, Never>?

    init(tokens: TrackerTokens, configuration: @escaping () -> URLSessionConfiguration = { .ephemeral }) {
        self.tokens = tokens
        self.configuration = configuration
    }

    var isRefreshing: Bool { task != nil }

    static func text(for event: GitLabClient.Event) -> String {
        switch event {
        case .fetched(let count): "\(count) fetched…"
        case .waiting(let seconds): "GitLab asked us to slow down. Waiting \(seconds) seconds…"
        }
    }

    // MARK: Connecting

    func beginConnecting(_ project: ChartProject) {
        guard !isRefreshing else { return }
        connecting = GitLabConnecting(project: project, tokens: tokens, configuration: configuration)
    }

    func finishConnecting(_ ready: GitLabConnecting.Ready, matching: Bool, on host: GitLabHost) {
        connecting = nil
        reset()
        var project = host.project()
        var connection = ready.connection
        connection.lastRefreshed = Self.now
        result = GitLab.connect(&project, to: connection, title: ready.title, with: ready.fetched,
                                matches: matching ? ready.matches : [], today: .now)
        fetched = ready.fetched
        host.apply(project, "Connect to GitLab")
        strip = .done
    }

    // MARK: Refreshing

    /// The GitLab connections to refresh: all of them, or just those with
    /// something on `sheet`.
    static func refreshable(in project: ChartProject, sheet: UUID? = nil) -> [UUID] {
        project.connections.filter { connection in
            guard connection.kind == GitLab.kind else { return false }
            guard let sheet else { return true }
            return project.sheet(withID: sheet)?.chart.items.contains { $0.external?.connection == connection.id } ?? false
        }.map(\.id)
    }

    /// Refreshes them, one after another.
    func refresh(sheet: UUID? = nil, on host: GitLabHost) {
        let waiting = Self.refreshable(in: host.project(), sheet: sheet)
        guard !isRefreshing, !waiting.isEmpty else { return }
        reset()
        strip = .running("Refreshing from GitLab…")
        run { for id in waiting { try await self.refresh(id, on: host) } }
    }

    private func reset() {
        result = GitLab.Result()
        fetched = GitLab.Fetched()
        isPush = false
        sent = []
        created = []
        notSent = []
        failures = []
    }

    private func run(_ work: @escaping () async throws -> Void) {
        task = Task {
            do {
                try await work()
                strip = .done
            } catch {
                // Cancelled, it has nothing to say.
                let isCancelled = error is CancellationError || Task.isCancelled
                if isPush, !(sent.isEmpty && created.isEmpty && failures.isEmpty && result.clashes.isEmpty) {
                    // What's been sent stays sent, so it's still reported.
                    if !isCancelled { failures.append(("Stopped", error.localizedDescription)) }
                    strip = .done
                } else {
                    strip = isCancelled ? nil : .failed(error.localizedDescription)
                }
            }
            task = nil
        }
    }

    func cancel() {
        answerTokenRequest(nil)
        answerReview(nil)
        answerMatches(nil)
        task?.cancel()
    }

    func closeStrip() { if !isRefreshing { strip = nil } }

    private func refresh(_ id: UUID, on host: GitLabHost) async throws {
        guard let connection = host.project().connection(withID: id) else { return }
        try await withClient(for: connection) { client in
            self.strip = .running("Refreshing from \(connection.name)…")
            let fetched = try await client.issues(
                GitLabClient.Choice(options: connection.options), in: connection.project,
                onChart: GitLab.issueNumbers(in: host.project(), connection: id), today: .now) { [weak self] event in
                    self?.strip = .running("Refreshing from \(connection.name): \(Self.text(for: event))")
                }
            try Task.checkCancellation()
            // Before adding an issue beside a task it may already be: one
            // whose making we never heard the end of, or drawn by hand.
            var matches = GitLab.nameMatches(in: host.project(), connection: id, with: fetched)
            if !matches.isEmpty {
                self.strip = nil // it's the person being waited for now
                let answer = await withCheckedContinuation { self.matchRequest = MatchRequest(matches: matches, answer: $0) }
                guard let answer else { throw CancellationError() }
                matches = answer
            }
            self.land(fetched, matching: matches, for: id, on: host)
        }
    }

    /// Runs `work` with a client for a connection, asking for a token if
    /// there's none, and running it again with another if that one won't do.
    private func withClient(for connection: Connection, _ work: (GitLabClient) async throws -> Void) async throws {
        // The file's word, so checked.
        guard let address = GitLabClient.Address(connection.server + "/a/b"), address.server == connection.server,
              !connection.project.isEmpty, connection.project.allSatisfy({ $0.isASCII && $0.isNumber }) else {
            throw GitLabClient.Failure(kind: .unreachable, message: "\(connection.name) has an address Gantlett can’t use.")
        }
        var token = tokens.load(connection.server)
        var refused: GitLabClient.Failure?
        while true {
            if token == nil {
                guard let given = await askForToken(connection.server, refused?.message ?? "There’s no token saved for this server.") else {
                    throw refused ?? CancellationError() as any Error
                }
                try tokens.save(given, connection.server)
                token = given
            }
            let client = GitLabClient(server: connection.server, token: token ?? "", configuration: configuration())
            defer { client.close() }
            do {
                return try await work(client)
            } catch let failure as GitLabClient.Failure where failure.kind == .signedOut || failure.kind == .needsScope {
                // Asked for again; what's saved is replaced only by another.
                refused = failure
                token = nil
            }
        }
    }

    // MARK: Sending changes back

    /// Shows what the chart has changed, for each connection in turn, and
    /// sends what's ticked: one issue at a time, each read again first.
    func review(on host: GitLabHost) {
        guard !isRefreshing else { return }
        reset()
        isPush = true
        let waiting = Self.refreshable(in: host.project()).filter { !GitLab.review(of: host.project(), connection: $0).isEmpty }
        guard !waiting.isEmpty else { return strip = .done }
        strip = .running("Asking GitLab what it can take…")
        run {
            for id in waiting {
                guard let connection = host.project().connection(withID: id) else { continue }
                var limits = GitLab.Limits()
                try await self.withClient(for: connection) { client in
                    self.strip = .running("Asking \(connection.name) what it can take…")
                    limits = try await client.limits()
                }
                try Task.checkCancellation()
                let project = host.project()
                let review = GitLab.review(of: project, connection: id, limits: limits)
                self.strip = nil // it's the person being waited for now
                let chosen = await withCheckedContinuation {
                    self.reviewing = GitLabReviewing(project: project, connection: connection, review: review, answer: $0)
                }
                guard let chosen else { throw CancellationError() }
                guard try await self.push(chosen, to: connection, on: host) else { return }
            }
        }
    }

    /// The person's answer: what to send, or nil to send nothing.
    func answerReview(_ chosen: GitLabReviewing.Chosen?) {
        guard let request = reviewing else { return }
        reviewing = nil
        request.answer.resume(returning: chosen)
    }

    /// One thing's worth of a push.
    private enum Job {
        case changes([GitLab.Offer])
        case new(GitLab.Draft)
    }

    /// Returns whether to go on to the next connection.
    private func push(_ chosen: GitLabReviewing.Chosen, to connection: Connection, on host: GitLabHost) async throws -> Bool {
        var queue = GitLab.grouped(chosen.offers).map(Job.changes) + chosen.drafts.map(Job.new)
        let total = queue.count
        do {
            // Given another token part way, it goes on from where it was.
            try await withClient(for: connection) { client in
                while let job = queue.first {
                    self.strip = .running("Sending \(total - queue.count + 1) of \(total) to \(connection.name)…")
                    switch job {
                    case .changes(let offers): try await self.push(offers, to: connection, with: client, on: host)
                    case .new(let draft):
                        // One of an issue's tasks is put in it as a change of
                        // its own, so trying again never makes it twice.
                        if let offer = try await self.create(draft, in: connection, with: client, on: host) {
                            queue[0] = .changes([offer])
                            continue
                        }
                    }
                    queue.removeFirst()
                }
            }
            return true
        } catch let failure as GitLabClient.Failure {
            if let job = queue.first { fail(job, failure.message, on: host) }
            for rest in queue.dropFirst() { fail(rest, "Not tried.", on: host) }
            return false
        }
    }

    /// Makes an issue from a task, and answers with what's left to send of
    /// it. Throws only what would fail them all.
    private func create(_ draft: GitLab.Draft, in connection: Connection, with client: GitLabClient, on host: GitLabHost) async throws -> GitLab.Offer? {
        let report: GitLabClient.Report = { [weak self] event in self?.strip = .running(Self.text(for: event)) }
        do {
            // One made a moment ago without our hearing of it would
            // otherwise be made again.
            let recent = try await client.recentIssues(titled: draft.name, in: connection.project, report: report)
            if let twin = recent.first(where: { !GitLab.isKnown($0, connection: connection.id, in: host.project()) }) {
                fail(.new(draft), "GitLab was given an issue with this name in the last day (\(twin.key)). Refresh to match them, or rename the task.", on: host)
                return nil
            }
            let issue: GitLab.Issue
            do {
                issue = try await client.createIssue(draft.body, in: connection.project, report: report)
            } catch let error where error is CancellationError || Task.isCancelled {
                fail(.new(draft), "Stopped while its issue was being made, so it may or may not have been. Refresh to see.", on: host)
                throw CancellationError()
            }
            fetched.issues.append(issue)
            let id = connection.id
            host.amend { GitLab.recordCreated(draft, as: issue, connection: id, in: &$0) }
            created.append(draft.item)
            let now = GitLab.Held(issue).values
            let names = GitLab.Field.allCases.filter { $0 != .parent && draft.sent[$0] != nil && draft.sent[$0] != now[$0] }.map { $0.label.lowercased() }
            if !names.isEmpty {
                failures.append((issue.key, "GitLab made it without the \(names.joined(separator: " or ")). The token’s role may not be allowed to set it."))
            }
            if let parent = draft.sent[.parent], parent != .null {
                let reference = ExternalReference(connection: id, kind: "issue", id: issue.id, key: issue.key)
                return GitLab.Offer(sheet: draft.sheet, item: draft.item, reference: reference, field: .parent, agreed: .null, chart: parent, value: parent)
            }
        } catch let failure as GitLabClient.Failure where failure.kind == .notFound || failure.kind == .refused {
            fail(.new(draft), failure.message, on: host)
        }
        return nil
    }

    private func fail(_ job: Job, _ why: String, on host: GitLabHost) {
        switch job {
        case .changes(let offers): fail(offers, why, on: host)
        case .new(let draft):
            failures.append((draft.name, why))
            if !notSent.contains(draft.item) { notSent.append(draft.item) }
        }
    }

    /// Sends one issue's changes. Throws only what would fail them all.
    private func push(_ offers: [GitLab.Offer], to connection: Connection, with client: GitLabClient, on host: GitLabHost) async throws {
        guard let reference = offers.first?.reference else { return }
        let report: GitLabClient.Report = { [weak self] event in self?.strip = .running(Self.text(for: event)) }
        do {
            var now = try await client.held(reference, in: connection.project, report: report)
            // The number is the file's word; the ID is what it stands for.
            guard now.id == reference.id else {
                return fail(offers, "\(reference.key) is something else in GitLab now. Refresh first.", on: host)
            }
            guard now.issue?.movedTo == nil else { return fail(offers, "The issue has been moved to another project.", on: host) }
            // Only when it's to change, since it takes a request of its own.
            if offers.contains(where: { $0.field == .parent }) {
                if var issue = now.issue {
                    issue.parent = try await client.parents(of: [now.id], in: connection.project, report: report)[now.id] ?? ""
                    now = GitLab.Held(issue)
                }
            }
            if let issue = now.issue { fetched.issues.append(issue) } // names whoever a clash is about
            var step = GitLab.step(offers, now: now.values)
            for clash in step.clashes {
                // Once, though the issue may be tried again with another token.
                result.clashes.removeAll { $0.item == clash.item && $0.field == clash.field }
                result.clashes.append(clash)
            }
            if !step.already.isEmpty { record(step.already.map { ($0, $0.value) }, now, on: host) }
            guard !step.sending.isEmpty else { return }
            let parent = step.sending.first { $0.field == .parent }
            step.sending.removeAll { $0.field == .parent }
            guard !step.sending.isEmpty else {
                if let parent { try await sendParent(parent, with: client, report: report, on: host) }
                return
            }
            if step.body["title"] != nil, let version = now.issue?.lockVersion { step.body["lock_version"] = version }
            land(step, try await client.held(reference, in: connection.project, changing: step.body, report: report), on: host)
            if let parent { try await sendParent(parent, with: client, report: report, on: host) }
        } catch let failure as GitLabClient.Failure where failure.kind == .notFound || failure.kind == .refused {
            fail(offers, failure.message, on: host)
        }
    }

    /// Last, puts one of GitLab's tasks in the issue it's in on the chart.
    /// Throws only what would fail them all.
    private func sendParent(_ offer: GitLab.Offer, with client: GitLabClient, report: @escaping GitLabClient.Report, on host: GitLabHost) async throws {
        do {
            let wanted = offer.value.string ?? ""
            guard try await client.setParent(of: offer.reference.id, to: wanted, report: report) == wanted else {
                return fail([offer], "GitLab didn’t take the parent. The token’s role may not be allowed to change it.", on: host)
            }
            host.amend { GitLab.recordPushed(offer, as: offer.value, checklist: nil, in: &$0) }
            if !sent.contains(offer.item), !created.contains(offer.item) { sent.append(offer.item) }
        } catch let failure as GitLabClient.Failure where failure.kind == .notFound || failure.kind == .refused {
            fail([offer], failure.message, on: host)
        }
    }

    /// What came back is what GitLab holds, whatever was asked for.
    private func land(_ step: GitLab.Step, _ after: GitLab.Held, on host: GitLabHost) {
        var took: [(GitLab.Offer, JSONValue)] = []
        var dropped: [GitLab.Offer] = []
        for offer in step.sending {
            let holds = after.values[offer.field] ?? .null
            if holds == offer.value {
                took.append((offer, holds))
            } else if offer.field == .assignees, holds != offer.agreed, holds.array?.isEmpty == false {
                took.append((offer, holds))
                failures.append((offer.reference.key, "GitLab didn’t keep everybody assigned."))
            } else {
                dropped.append(offer)
            }
        }
        if let first = took.first {
            // At once, so stopping halfway leaves a true record.
            record(took, after, on: host)
            sent.append(first.0.item)
        }
        if !dropped.isEmpty {
            let names = dropped.map { $0.field.label.lowercased() }.joined(separator: " or ")
            fail(dropped, "GitLab didn’t take the \(names). The token’s role may not be allowed to change it.", on: host)
        }
    }

    private func record(_ took: [(GitLab.Offer, JSONValue)], _ held: GitLab.Held, on host: GitLabHost) {
        let checklist = held.issue?.checklist
        host.amend { project in
            for (offer, value) in took { GitLab.recordPushed(offer, as: value, checklist: checklist, in: &project) }
        }
    }

    private func fail(_ offers: [GitLab.Offer], _ why: String, on host: GitLabHost) {
        guard let offer = offers.first else { return }
        let name = host.project().sheet(withID: offer.sheet)?.chart.item(withID: offer.item)?.name ?? ""
        failures.append((offer.reference.key.isEmpty ? name : offer.reference.key, why))
        if !notSent.contains(offer.item) { notSent.append(offer.item) }
    }

    /// Why anything wasn't sent, each reason once, after what it's true of.
    var reasons: [String] {
        var order: [String] = []
        for failure in failures where !order.contains(failure.why) { order.append(failure.why) }
        return order.map { why in
            var keys: [String] = []
            for failure in failures where failure.why == why && !keys.contains(failure.key) { keys.append(failure.key) }
            if keys.count > 8 { keys = keys.prefix(8) + ["and \(keys.count - 8) more"] }
            return "\(keys.joined(separator: ", ")): \(why)"
        }
    }

    /// Which to connect (none, to add them as new), or nil to stop there.
    func answerMatches(_ matches: [GitLab.NameMatch]?) {
        guard let request = matchRequest else { return }
        matchRequest = nil
        request.answer.resume(returning: matches)
    }

    private func land(_ fetched: GitLab.Fetched, matching matches: [GitLab.NameMatch], for id: UUID, on host: GitLabHost) {
        let before = host.project()
        var project = before
        GitLab.adopt(matches, connection: id, in: &project)
        let result = GitLab.refresh(&project, connection: id, with: fetched, today: .now)
        self.result.add(result)
        self.fetched.issues += fetched.issues
        // The time only along with a change, or every refresh would leave
        // the document edited.
        guard project != before else { return }
        if let index = project.connections.firstIndex(where: { $0.id == id }) { project.connections[index].lastRefreshed = Self.now }
        host.apply(project, "Refresh from GitLab")
    }

    /// To the second, as it's saved.
    private static var now: Date { Date(timeIntervalSince1970: Date.now.timeIntervalSince1970.rounded(.down)) }

    // MARK: Asking for a token

    private func askForToken(_ server: String, _ reason: String) async -> String? {
        await withCheckedContinuation { tokenRequest = TokenRequest(server: server, reason: reason, answer: $0) }
    }

    /// The person's answer: a token, or nil to give up.
    func answerTokenRequest(_ token: String?) {
        guard let request = tokenRequest else { return }
        tokenRequest = nil
        let token = token?.trimmingCharacters(in: .whitespacesAndNewlines) ?? ""
        request.answer.resume(returning: token.isEmpty ? nil : token)
    }

    // MARK: What happened

    /// The parts with something to count.
    var parts: [Tally] {
        Part.allCases.map { Tally(part: $0, count: items(in: $0).count) }.filter { $0.count > 0 }
    }

    private func items(in part: Part) -> [UUID] {
        switch part {
        case .sent: sent
        case .created: created
        case .notSent: notSent
        case .updated: result.updated
        case .added: result.added
        case .clashes: result.clashes.map(\.item)
        case .notFound: result.notFound
        case .moved: result.moved
        case .backToFront: result.backToFront
        }
    }

    /// Where GitLab has what the open list is about; nothing once it closes.
    func outlines(in project: ChartProject) -> [GitLab.Outline] {
        if let reviewing { return GitLab.outlines(of: reviewing.chosen.offers, in: project) }
        return isSettling ? GitLab.outlines(of: result.clashes, in: project) : []
    }

    /// What to select for a part: on the tab in front if any are there, or
    /// the first that has some.
    func selection(for part: Part, in project: ChartProject) -> (sheet: UUID, items: Set<UUID>)? {
        let wanted = Set(items(in: part))
        for sheet in [project.sheets[project.activeIndex]] + project.sheets {
            let found = wanted.intersection(sheet.chart.items.map(\.id))
            if !found.isEmpty { return (sheet.id, found) }
        }
        return nil
    }

    /// Settles the clashes chosen (true for GitLab's, false for the
    /// chart's), by their place in `result.clashes`, as one undo step. The
    /// rest stay as they are, for the next refresh to find again.
    func settle(_ choices: [Int: Bool], on host: GitLabHost) {
        isSettling = false
        guard !choices.isEmpty else { return }
        var project = host.project()
        for (index, clash) in result.clashes.enumerated() {
            if let takingGitLabs = choices[index] { GitLab.resolve(clash, takingGitLabs: takingGitLabs, in: &project, with: fetched) }
        }
        result.clashes = result.clashes.enumerated().filter { choices[$0.offset] == nil }.map(\.element)
        if result.clashes.isEmpty { strip = nil }
        host.apply(project, "Settle Clashes")
    }
}

nonisolated private extension GitLab.Result {
    mutating func add(_ other: GitLab.Result) {
        added += other.added
        updated += other.updated
        clashes += other.clashes
        notFound += other.notFound
        moved += other.moved
        backToFront += other.backToFront
    }
}
