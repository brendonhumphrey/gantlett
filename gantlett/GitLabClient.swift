import Foundation

/// Reads a GitLab project over its REST API (see `docs/spec/gitlab.md`,
/// Talking to the server). One request at a time, and nothing is written.
/// The port's `net/GitLabClient`.
///
/// The token is sent only to the server it was given for: a redirect
/// anywhere else is an error, not followed. It never appears in an error, a
/// log, or an address. Cancelling the task a call runs in stops it.
nonisolated struct GitLabClient: Sendable {
    /// A project's address as copied from a browser, taken apart.
    struct Address: Equatable, Sendable {
        /// `https://host:port`, as a connection and the Keychain name it.
        var server: String
        /// `tools/planner`.
        var path: String

        var host: String { URLComponents(string: server)?.host ?? server }
        /// Whether the token could be read on the way, which the person is
        /// warned about.
        var isUnencrypted: Bool { server.hasPrefix("http:") }

        init?(_ text: String) {
            var text = text.trimmingCharacters(in: .whitespacesAndNewlines)
            if !text.contains("://") { text = "https://" + text }
            guard let url = URLComponents(string: text), let scheme = url.scheme?.lowercased(), scheme == "https" || scheme == "http",
                  let host = url.host?.lowercased(), !host.isEmpty else { return nil }
            // A page within the project ("/-/issues/42") is still that project.
            var path = url.path.components(separatedBy: "/-/")[0]
            while path.hasSuffix("/") || path.hasSuffix("/-") { path.removeLast(path.hasSuffix("/") ? 1 : 2) }
            path = String(path.drop { $0 == "/" })
            if path.hasSuffix(".git") { path.removeLast(4) }
            // A project is always inside a group or a person's namespace.
            guard path.contains("/"), !path.contains("//") else { return nil }
            self.path = path
            server = "\(scheme)://\(host)" + (url.port.map { ":\($0)" } ?? "")
        }
    }

    struct Failure: LocalizedError, Equatable, Sendable {
        /// `needsScope`: the token can read but not write. `refused`: this
        /// change, for what it says.
        enum Kind: Sendable { case signedOut, needsScope, forbidden, notFound, refused, redirected, unreachable, server, unreadable }
        var kind: Kind
        /// In plain words, for the person.
        var message: String
        var errorDescription: String? { message }
    }

    struct Project: Equatable, Sendable {
        /// Its number, which outlives a rename.
        var id: String
        var name: String
        var path: String
    }

    /// Which issues a connection asks for: its `options`.
    struct Choice: Equatable, Sendable {
        /// Or what's open, and closed in the last 30 days.
        var isEverything = false
        var label = ""
        var milestone = ""

        init(isEverything: Bool = false, label: String = "", milestone: String = "") {
            self.isEverything = isEverything
            self.label = label
            self.milestone = milestone
        }

        init(options: [String: JSONValue]) {
            self.init(isEverything: options["issues"]?.string == "all", label: options["label"]?.string ?? "",
                      milestone: options["milestone"]?.string ?? "")
        }

        var options: [String: JSONValue] {
            var options: [String: JSONValue] = [:]
            if isEverything { options["issues"] = .string("all") }
            if !label.isEmpty { options["label"] = .string(label) }
            if !milestone.isEmpty { options["milestone"] = .string(milestone) }
            return options
        }

        /// `others` with this choice in place of the one it holds.
        func replacing(in others: [String: JSONValue]) -> [String: JSONValue] {
            others.filter { !["issues", "label", "milestone"].contains($0.key) }.merging(options) { $1 }
        }
    }

    enum Event: Equatable, Sendable {
        case fetched(Int)
        /// The server asked us to slow down, for this many seconds.
        case waiting(Int)
    }

    static let recentDays = 30
    static let pageSize = 100
    /// Above this many, connecting asks for a narrower choice.
    static let mostIssues = 1000
    private static let mostRedirects = 3

    let server: String
    private let token: String
    private let session: URLSession

    init(server: String, token: String, configuration: URLSessionConfiguration = .ephemeral) {
        self.server = server
        self.token = token.trimmingCharacters(in: .whitespacesAndNewlines)
        // Nothing from here is kept, and no cookie signs us in as somebody
        // else.
        configuration.urlCache = nil
        configuration.httpCookieStorage = nil
        configuration.httpShouldSetCookies = false
        configuration.timeoutIntervalForRequest = 30
        session = URLSession(configuration: configuration, delegate: RedirectRefuser(), delegateQueue: nil)
    }

    private var host: String { URLComponents(string: server)?.host ?? server }

    /// Hands every redirect back rather than following it, since following
    /// would carry the token along.
    final class RedirectRefuser: NSObject, URLSessionTaskDelegate, Sendable {
        func urlSession(_ session: URLSession, task: URLSessionTask, willPerformHTTPRedirection response: HTTPURLResponse,
                        newRequest request: URLRequest, completionHandler: @escaping @Sendable (URLRequest?) -> Void) {
            completionHandler(nil)
        }
    }

    // MARK: - Requests

    typealias Query = [(name: String, value: String)]
    typealias Report = @MainActor @Sendable (Event) -> Void

    private struct Answer {
        var body: JSONValue
        var nextPage: Int
        var total: Int?
    }

    private static func encoded(_ text: String) -> String {
        // Everything but these, since a "+" left as it is would be read as a
        // space, and a "/" in a project's path as another part of the address.
        text.addingPercentEncoding(withAllowedCharacters: CharacterSet(charactersIn: "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789-._~")) ?? ""
    }

    /// Lets go of the session, which otherwise lasts as long as the app.
    func close() { session.finishTasksAndInvalidate() }

    /// Reads what's at `path`, or changes the fields in `change`, or with
    /// `isNew` makes something with them.
    private func get(_ path: String, _ query: Query = [], change: [String: JSONValue]? = nil, isNew: Bool = false, missing: String? = nil,
                     report: Report?) async throws -> Answer {
        // Once a change is on its way, no answer doesn't mean it didn't
        // happen.
        let perhaps = change == nil ? "" : isNew ? Self.perhapsMade : " The last change may or may not have been made; refresh to see."
        var address = "\(server)/api/v4/\(path)"
        if !query.isEmpty {
            address += "?" + query.map { "\(Self.encoded($0.name))=\(Self.encoded($0.value))" }.joined(separator: "&")
        }
        guard let url = URL(string: address) else { throw unreadable }
        return try await send(url, body: change, verb: change == nil ? "GET" : isNew ? "POST" : "PUT", isChange: change != nil, isNew: isNew,
                              missing: missing, perhaps: perhaps, report: report)
    }

    private func send(_ address: URL, body: [String: JSONValue]?, verb: String, isChange: Bool, isNew: Bool, missing: String?, perhaps: String,
                      report: Report?) async throws -> Answer {
        var url = address
        var redirects = 0
        while true {
            try Task.checkCancellation()
            var request = URLRequest(url: url)
            request.setValue(token, forHTTPHeaderField: "PRIVATE-TOKEN")
            request.setValue("application/json", forHTTPHeaderField: "Accept")
            request.setValue("Gantlett", forHTTPHeaderField: "User-Agent")
            if let body {
                request.httpMethod = verb
                request.setValue("application/json", forHTTPHeaderField: "Content-Type")
                request.httpBody = try JSONEncoder().encode(body)
            }
            let data: Data
            let response: HTTPURLResponse
            do {
                let (body, answer) = try await session.data(for: request)
                guard let answer = answer as? HTTPURLResponse else { throw unreadable }
                (data, response) = (body, answer)
            } catch let error as URLError {
                try Task.checkCancellation()
                var failure = failure(for: error)
                failure.message += perhaps
                throw failure
            }
            switch response.statusCode {
            case 300..<400:
                let target = response.value(forHTTPHeaderField: "Location").flatMap { URL(string: $0, relativeTo: url)?.absoluteURL }
                redirects += 1
                guard let target, isOnServer(target), redirects <= Self.mostRedirects, !isChange else {
                    throw Failure(kind: .redirected, message: "\(host) sent us on to another address (\(target?.host() ?? "unknown")), so the token wasn’t sent there. Connect using that address if it’s the right one.")
                }
                url = target
            case 429:
                let seconds = min(max(response.value(forHTTPHeaderField: "Retry-After").flatMap { Int($0) } ?? 1, 1), 300)
                await report?(.waiting(seconds))
                try await Task.sleep(for: .seconds(seconds))
            default:
                do {
                    return try answer(data, response, isChange: isChange, isNew: isNew, missing: missing)
                } catch var failure as Failure where failure.kind == .server || failure.kind == .unreadable {
                    failure.message += perhaps
                    throw failure
                }
            }
        }
    }

    private func isOnServer(_ url: URL) -> Bool {
        func parts(_ url: URL?) -> [String?] {
            [url?.scheme?.lowercased(), url?.host()?.lowercased(), String(url?.port ?? (url?.scheme?.lowercased() == "https" ? 443 : 80))]
        }
        return parts(url) == parts(URL(string: server))
    }

    private func answer(_ data: Data, _ response: HTTPURLResponse, isChange: Bool, isNew: Bool, missing: String?) throws -> Answer {
        let body = try? JSONDecoder().decode(JSONValue.self, from: data)
        switch response.statusCode {
        case isNew ? 201 : 200:
            guard let body else { throw unreadable }
            return Answer(body: body, nextPage: response.value(forHTTPHeaderField: "X-Next-Page").flatMap { Int($0) } ?? 0,
                          total: response.value(forHTTPHeaderField: "X-Total").flatMap { Int($0) })
        case 401:
            throw Failure(kind: .signedOut, message: "\(host) didn’t accept the token. It may have expired or been revoked.")
        case 403:
            let scope = body?.object?["scope"]?.string
            if isChange {
                throw scope == nil ? Failure(kind: .forbidden, message: "The token’s role in this project isn’t allowed to make this change.")
                                   : Failure(kind: .needsScope, message: "The token can only read. Sending changes needs one with the api scope.")
            }
            throw Failure(kind: .forbidden, message: "The token isn’t allowed to read this. It needs "
                          + (scope.map { "one of these scopes: \($0)." } ?? "the read_api scope."))
        case 404:
            throw Failure(kind: .notFound, message: missing ?? "\(host) has no such project, or this token can’t see it.")
        case 409 where isChange:
            throw Failure(kind: .refused, message: "Somebody else was changing it at the same moment.")
        case 400 where isChange, 422 where isChange:
            let why = Self.reason(body)
            throw Failure(kind: .refused, message: why.isEmpty ? "GitLab refused the change." : "GitLab refused the change: \(why).")
        default:
            throw Failure(kind: .server, message: "\(host) answered with an error (\(response.statusCode)).")
        }
    }

    /// GitLab's reason for refusing a change, as text: `{"message": "…"}`,
    /// `{"message": {"field": ["…"]}}`, or `{"error": "…"}`.
    private static func reason(_ body: JSONValue?) -> String {
        guard let fields = body?.object?["message"]?.object else {
            return body?.object?["message"]?.string ?? body?.object?["error"]?.string ?? ""
        }
        return fields.sorted { $0.key < $1.key }.map { field, why in
            (field == "base" ? "" : field.replacingOccurrences(of: "_", with: " ") + " ")
                + (why.array ?? []).compactMap(\.string).joined(separator: ", ")
        }.joined(separator: "; ")
    }

    private var unreadable: Failure { Failure(kind: .unreadable, message: "\(host) didn’t answer as GitLab does.") }

    private func failure(for error: URLError) -> Failure {
        let message = switch error.code {
        case .timedOut:
            "\(host) took too long to answer."
        case .serverCertificateUntrusted, .serverCertificateHasUnknownRoot, .serverCertificateHasBadDate, .serverCertificateNotYetValid,
             .secureConnectionFailed:
            "\(host)’s certificate isn’t one this computer trusts. If it’s from your own authority, add that to the system’s trusted certificates."
        case .appTransportSecurityRequiresSecureConnection:
            "An unencrypted connection is only allowed to a server on your own network. Connect with https instead."
        default:
            "Couldn’t reach \(host)."
        }
        return Failure(kind: .unreachable, message: message)
    }

    // MARK: - What's asked for

    func project(at path: String) async throws -> Project {
        let answer = try await get("projects/\(Self.encoded(path))", report: nil)
        guard let object = answer.body.object, case .integer(let id)? = object["id"] else { throw unreadable }
        return Project(id: String(id), name: object["name"]?.string ?? "", path: object["path_with_namespace"]?.string ?? "")
    }

    /// What the server can take, from its version and tier. One too old to
    /// say, or that won't, is too old for start dates.
    func limits() async throws -> GitLab.Limits {
        do {
            let object = try await get("metadata", report: nil).body.object ?? [:]
            return GitLab.Limits(version: object["version"]?.string ?? "", isEnterprise: object["enterprise"] == .bool(true),
                                 plan: object["plan"]?.string ?? "")
        } catch let failure as Failure where failure.kind == .notFound || failure.kind == .forbidden {
            return GitLab.Limits(setsStart: false)
        }
    }

    /// The issue or milestone a reference stands for, having changed the
    /// fields in `change`, if any, all in one request. Answers with it as it
    /// now is, which is the only way to know what was taken: GitLab leaves
    /// out what the token's role may not change and still says it went well.
    func held(_ reference: ExternalReference, in project: String, changing change: [String: JSONValue]? = nil,
              report: Report? = nil) async throws -> GitLab.Held {
        guard let path = GitLab.path(of: reference) else {
            throw Failure(kind: .notFound, message: "Its number in GitLab isn’t known. Refresh first.")
        }
        let missing = path.hasPrefix("issues") ? "The issue has been deleted, or this token can’t see it."
                                               : "The milestone has been deleted, or belongs to a group rather than this project."
        let body = try await get("projects/\(project)/\(path)", change: change, missing: missing, report: report).body
        guard let held = GitLab.Held(json: body, for: reference) else { throw unreadable }
        return held
    }

    // MARK: What holds what, which is GraphQL's alone to say

    /// GraphQL answers `200` to a refusal, saying why in `errors`.
    private func graph(_ query: String, _ variables: [String: JSONValue], isRead: Bool, report: Report?) async throws -> JSONValue {
        guard let url = URL(string: "\(server)/api/graphql") else { throw unreadable }
        let answer = try await send(url, body: ["query": .string(query), "variables": .object(variables)], verb: "POST", isChange: !isRead, isNew: false,
                                    missing: "\(host) has no GraphQL API.",
                                    perhaps: isRead ? "" : " The last change may or may not have been made; refresh to see.", report: report).body
        if let error = answer.object?["errors"]?.array?.first { throw Self.refused(error.object?["message"]?.string ?? "") }
        guard let data = answer.object?["data"], data.object != nil else { throw unreadable }
        return data
    }

    private static func refused(_ why: String) -> Failure { Failure(kind: .refused, message: "GitLab refused the change: \(why).") }

    /// The same IDs as REST's.
    private static let workItem = "gid://gitlab/WorkItem/"
    private static func identifier(of item: JSONValue?) -> String {
        item?.object?["id"]?.string?.split(separator: "/").last.map(String.init) ?? ""
    }

    /// The ID of what holds a work item, empty for nothing.
    private static func parent(of item: JSONValue) -> String {
        let widgets = item.object?["widgets"]?.array ?? []
        return widgets.lazy.compactMap { $0.object?["parent"] }.first { $0.object != nil }.map { identifier(of: $0) } ?? ""
    }

    /// Which issue holds each of these tasks (by ID, empty for none),
    /// leaving out any it can't see.
    func parents(of ids: [String], in project: String, report: Report? = nil) async throws -> [String: String] {
        var found: [String: String] = [:]
        for start in stride(from: 0, to: ids.count, by: Self.pageSize) {
            let some = ids[start..<min(start + Self.pageSize, ids.count)].map { JSONValue.string(Self.workItem + $0) }
            let data = try await graph("query($project: [ID!], $ids: [WorkItemID!]) { projects(ids: $project) { nodes { workItems(ids: $ids, first: 100) { nodes { id widgets(onlyTypes: [HIERARCHY]) { ... on WorkItemWidgetHierarchy { parent { id } } } } } } } }",
                                       ["project": .array([.string("gid://gitlab/Project/\(project)")]), "ids": .array(some)], isRead: true, report: report)
            let items = data.object?["projects"]?.object?["nodes"]?.array?.first?.object?["workItems"]?.object?["nodes"]?.array ?? []
            for item in items { found[Self.identifier(of: item)] = Self.parent(of: item) }
        }
        return found
    }

    /// Puts a task in an issue, or with an empty `parent` out of it, and
    /// answers with the one it's then in.
    func setParent(of id: String, to parent: String, report: Report? = nil) async throws -> String {
        let data = try await graph("mutation($id: WorkItemID!, $parent: WorkItemID) { workItemUpdate(input: { id: $id, hierarchyWidget: { parentId: $parent } }) { errors workItem { id widgets(onlyTypes: [HIERARCHY]) { ... on WorkItemWidgetHierarchy { parent { id } } } } } }",
                                   ["id": .string(Self.workItem + id), "parent": parent.isEmpty ? .null : .string(Self.workItem + parent)],
                                   isRead: false, report: report)
        let update = data.object?["workItemUpdate"]?.object
        guard let item = update?["workItem"], item.object != nil else { throw Self.refused(update?["errors"]?.array?.first?.string ?? "") }
        return Self.parent(of: item)
    }

    private static let perhapsMade = " The issue may or may not have been made; refresh to see."

    /// Makes an issue. Never sent twice by itself: with no answer, there's
    /// no telling whether it was made.
    func createIssue(_ body: [String: JSONValue], in project: String, report: Report? = nil) async throws -> GitLab.Issue {
        let made = try await get("projects/\(project)/issues", change: body, isNew: true,
                                 missing: "The project has gone, or this token can’t see it.", report: report).body
        guard let issue = GitLab.Issue(json: made) else {
            throw Failure(kind: .unreadable, message: unreadable.message + Self.perhapsMade)
        }
        return issue
    }

    /// The open issues made in the last day with exactly this title, which
    /// is how one made without our hearing of it is found.
    func recentIssues(titled title: String, in project: String, report: Report? = nil) async throws -> [GitLab.Issue] {
        let since = Date.now.addingTimeInterval(-86_400).formatted(.iso8601)
        let found = try await get("projects/\(project)/issues",
                                  [("scope", "all"), ("state", "opened"), ("created_after", since), ("in", "title"), ("search", title),
                                   ("per_page", String(Self.pageSize))], report: report).body
        return GitLab.Fetched(json: found.array ?? []).issues.filter { $0.title == title }
    }

    /// How many issues `choice` would bring, without fetching them. At
    /// most: one changed but not closed in the last 30 days is counted, and
    /// dropped when fetched.
    func count(_ choice: Choice, in project: String, today: Date) async throws -> Int {
        var sum = 0
        for query in Self.queries(for: choice, today: today) {
            // GitLab leaves the total out above ten thousand.
            sum += try await get("projects/\(project)/issues", query + [("per_page", "1")], report: nil).total ?? 10_001
        }
        return sum
    }

    /// Everything `choice` asks for, and every issue in `onChart` (ID to
    /// number), so one that has been closed or relabelled out of the choice
    /// is still updated. All of it or none: what was missing from half would
    /// read as not found.
    func issues(_ choice: Choice, in project: String, onChart: [String: String], today: Date,
                report: Report? = nil) async throws -> GitLab.Fetched {
        var found: [JSONValue] = []
        for query in Self.queries(for: choice, today: today) {
            try await list("projects/\(project)/issues", query, into: &found, report: report)
        }
        if !choice.isEverything {
            // Changed lately, but closed before then.
            let since = Self.recentDay(before: today)
            found.removeAll { issue in
                guard issue.object?["state"]?.string == "closed", let closed = issue.object?["closed_at"]?.string.flatMap(Self.moment) else { return false }
                return closed < since
            }
        }
        let have = Set(GitLab.Fetched(json: found).issues.map(\.id))
        let missing = onChart.filter { !have.contains($0.key) }.values.sorted()
        for start in stride(from: 0, to: missing.count, by: Self.pageSize) {
            let numbers = missing[start..<min(start + Self.pageSize, missing.count)]
            try await list("projects/\(project)/issues", [("scope", "all")] + numbers.map { ("iids[]", $0) }, into: &found, report: report)
        }
        var fetched = GitLab.Fetched(json: found)
        fetched.notFound = Set(onChart.keys).subtracting(fetched.issues.map(\.id))
        let tasks = fetched.issues.filter(\.isTask).map(\.id)
        if !tasks.isEmpty {
            do {
                let parents = try await parents(of: tasks, in: project, report: report)
                for index in fetched.issues.indices where fetched.issues[index].isTask { fetched.issues[index].parent = parents[fetched.issues[index].id] }
            } catch let failure as Failure where [.notFound, .forbidden, .refused].contains(failure.kind) {
                // A server too old to say, or not telling this token: the
                // rest is still worth having.
            }
        }
        return fetched
    }

    private func list(_ path: String, _ query: Query, into found: inout [JSONValue], report: Report?) async throws {
        var page = 1
        while true {
            let answer = try await get(path, query + [("per_page", String(Self.pageSize)), ("page", String(page))], report: report)
            guard let entries = answer.body.array else { throw unreadable }
            found += entries
            await report?(.fetched(found.count))
            // A server that names the page we're on as the next would have
            // us here for ever.
            guard answer.nextPage > page else { return }
            page = answer.nextPage
        }
    }

    private static func queries(for choice: Choice, today: Date) -> [Query] {
        // In the order they were made, so one added while we read doesn't
        // shift the pages.
        var common: Query = [("scope", "all"), ("order_by", "created_at"), ("sort", "asc")]
        if !choice.label.isEmpty { common.append(("labels", choice.label)) }
        if !choice.milestone.isEmpty { common.append(("milestone", choice.milestone)) }
        guard !choice.isEverything else { return [common] }
        // Closing an issue updates it, so everything closed lately is among
        // what changed lately.
        return [common + [("state", "opened")],
                common + [("state", "closed"), ("updated_after", recentDay(before: today).formatted(.iso8601))]]
    }

    /// The start, by UTC, of the day 30 before `today` as the person has it.
    private static func recentDay(before today: Date) -> Date {
        let day = Calendar.current.dateComponents([.year, .month, .day], from: today)
        var utc = Calendar(identifier: .gregorian)
        utc.timeZone = .gmt
        let start = utc.date(from: DateComponents(year: day.year, month: day.month, day: day.day)) ?? today
        return utc.date(byAdding: .day, value: -recentDays, to: start) ?? today
    }

    /// GitLab writes moments with fractions of a second.
    private static func moment(_ text: String) -> Date? {
        (try? Date(text, strategy: Date.ISO8601FormatStyle(includingFractionalSeconds: true))) ?? (try? Date(text, strategy: .iso8601))
    }
}
