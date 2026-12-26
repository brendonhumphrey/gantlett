import SwiftUI

/// The focused window's GitLab commands, for the File menu (see
/// `ChartInterchangeActions`). Each nil when there's nothing for it to do.
nonisolated struct GitLabActions {
    var connect: (() -> Void)?
    var refresh: (() -> Void)?
    var review: (() -> Void)?
}

private struct GitLabActionsKey: FocusedValueKey {
    typealias Value = GitLabActions
}

extension FocusedValues {
    var gitLabActions: GitLabActions? {
        get { self[GitLabActionsKey.self] }
        set { self[GitLabActionsKey.self] = newValue }
    }
}

/// File ▸ Connect to GitLab…, Refresh from GitLab, and Review Changes for
/// GitLab…, under Import and Export, since they too bring a schedule in and
/// take it out.
struct GitLabMenuCommands: View {
    @FocusedValue(\.gitLabActions) private var actions

    var body: some View {
        Divider()
        Button("Connect to GitLab…") { actions?.connect?() }
            .disabled(actions?.connect == nil)
        Button("Refresh from GitLab") { actions?.refresh?() }
            .disabled(actions?.refresh == nil)
        Button("Review Changes for GitLab…") { actions?.review?() }
            .disabled(actions?.review == nil)
    }
}

/// The strip between the tabs and the canvas: how a refresh is going, with
/// Cancel, and then what it did, each part of which selects its tasks. It
/// belongs to the document rather than to the assistant, whose pane may be
/// closed, and takes no room when there's nothing to say.
///
/// Everything GitLab puts on screen hangs off it: the Connect sheet, the
/// clash list, and the question of a token.
struct GitLabStrip: View {
    @Bindable var sync: GitLabSync
    let host: GitLabHost
    var onSelect: (_ sheet: UUID, _ items: Set<UUID>) -> Void
    /// Brings a task into view, clear of the list over the canvas.
    var onShow: (_ sheet: UUID, _ item: UUID) -> Void
    @State private var tokenDraft = ""

    var body: some View {
        VStack(spacing: 0) {
            if let strip = sync.strip {
                VStack(alignment: .leading, spacing: 3) {
                    HStack(spacing: 8) {
                        content(strip)
                    }
                    if strip == .done {
                        ForEach(sync.reasons, id: \.self) { reason in
                            Text(verbatim: reason)
                                .foregroundStyle(.secondary)
                                .fixedSize(horizontal: false, vertical: true)
                        }
                    }
                }
                .font(.system(size: 12))
                .padding(.horizontal, 10)
                .padding(.vertical, 5)
                .frame(maxWidth: .infinity, alignment: .leading)
                .background(.background.secondary)
                .overlay(alignment: .bottom) { Divider() }
            }
        }
        .frame(maxWidth: .infinity)
        .sheet(item: $sync.connecting) { connecting in
            GitLabConnectView(connecting: connecting,
                              onConnect: { sync.finishConnecting($0, matching: $1, on: host) },
                              onCancel: {
                                  connecting.cancel()
                                  sync.connecting = nil
                              })
        }
        .sheet(isPresented: $sync.isSettling) {
            GitLabClashesView(project: host.project(), clashes: sync.result.clashes, fetched: sync.fetched,
                              onShow: onShow,
                              onSettle: { sync.settle($0, on: host) },
                              onCancel: { sync.isSettling = false })
        }
        .sheet(item: Binding(get: { sync.reviewing }, set: { if $0 == nil { sync.answerReview(nil) } })) { reviewing in
            GitLabReviewView(reviewing: reviewing, onShow: onShow, onAnswer: sync.answerReview)
        }
        .sheet(item: Binding(get: { sync.matchRequest }, set: { if $0 == nil { sync.answerMatches(nil) } })) { request in
            GitLabMatching(matches: request.matches, onMatch: { sync.answerMatches($0 ? request.matches : []) },
                           onCancel: { sync.answerMatches(nil) })
                .padding(20)
                .frame(width: 480)
        }
        // Answered by its buttons alone (Escape is Cancel's), so the
        // binding has nothing to do when the alert goes.
        .alert(sync.isPush ? "Review Changes for GitLab" : "Refresh from GitLab", isPresented: Binding(get: { sync.tokenRequest != nil }, set: { _ in }),
               presenting: sync.tokenRequest) { _ in
            SecureField("Access token", text: $tokenDraft)
            Button(sync.isPush ? "Continue" : "Refresh") { answerToken(tokenDraft) }
            Button("Cancel", role: .cancel) { answerToken(nil) }
        } message: { request in
            // The file named this server, so the person is shown where the
            // token would go.
            Text(verbatim: "\(request.reason)\n\nEnter an access token for \(request.server)."
                 + (request.server.hasPrefix("http:") ? " This connection isn’t encrypted, so the token can be read on the way." : ""))
        }
    }

    private func answerToken(_ token: String?) {
        tokenDraft = ""
        sync.answerTokenRequest(token)
    }

    @ViewBuilder
    private func content(_ strip: GitLabSync.Strip) -> some View {
        switch strip {
        case .running(let text):
            ProgressView().controlSize(.small)
            Text(verbatim: text).lineLimit(1).truncationMode(.middle)
            Spacer()
            Button("Cancel") { sync.cancel() }.controlSize(.small)
        case .failed(let message):
            Text(verbatim: message)
            Spacer()
            close
        case .done:
            Text("GitLab:")
            if sync.parts.isEmpty { Text(sync.isPush ? "there’s nothing to send." : "nothing has changed.") }
            ForEach(sync.parts) { tally in
                Button {
                    if let found = sync.selection(for: tally.part, in: host.project()) { onSelect(found.sheet, found.items) }
                } label: {
                    Text(verbatim: tally.label).underline()
                }
                .buttonStyle(.plain)
                .foregroundStyle(.tint)
                .help("Select these tasks")
            }
            Spacer()
            if !sync.result.clashes.isEmpty {
                Button("Settle Clashes…") { sync.isSettling = true }.controlSize(.small)
            }
            close
        }
    }

    private var close: some View {
        Button { sync.closeStrip() } label: { Image(systemName: "xmark") }
            .buttonStyle(.borderless)
            .help("Close")
            .accessibilityLabel("Close")
    }
}

/// File ▸ Connect to GitLab…: the address and token, then which issues, then
/// whether tasks with the same names are those issues.
struct GitLabConnectView: View {
    @Bindable var connecting: GitLabConnecting
    var onConnect: (_ ready: GitLabConnecting.Ready, _ matching: Bool) -> Void
    var onCancel: () -> Void
    @Environment(\.openURL) private var openURL
    @FocusState private var addressFocused: Bool

    var body: some View {
        VStack(alignment: .leading, spacing: 14) {
            if let ready = connecting.ready, !ready.matches.isEmpty {
                GitLabMatching(matches: ready.matches, onMatch: { onConnect(ready, $0) }, onCancel: onCancel)
            } else {
                form
            }
        }
        .padding(20)
        .frame(width: 480)
        .onChange(of: connecting.ready?.connection.id) {
            if let ready = connecting.ready, ready.matches.isEmpty { onConnect(ready, false) }
        }
    }

    @ViewBuilder
    private var form: some View {
        Text("Connect to GitLab").font(.headline)
        Grid(alignment: .leadingFirstTextBaseline, horizontalSpacing: 10, verticalSpacing: 10) {
            GridRow {
                Text("Project address").gridColumnAlignment(.trailing)
                TextField("", text: $connecting.address, prompt: Text(verbatim: "https://gitlab.example.com/group/project"))
                    .focused($addressFocused)
                    .onChange(of: addressFocused) { if !addressFocused { connecting.finishAddress() } }
            }
            if connecting.parsed?.isUnencrypted == true {
                GridRow {
                    Color.clear.gridCellUnsizedAxes([.horizontal, .vertical])
                    Toggle("Connect without encryption. The token can be read on the way.", isOn: $connecting.allowsUnencrypted)
                }
            }
            GridRow {
                Text("Access token")
                HStack {
                    SecureField("", text: $connecting.token, prompt: Text(connecting.hasSavedToken ? "Saved in the Keychain" : ""))
                    Button("Create Token…") { if let page = connecting.tokenPage { openURL(page) } }
                        .disabled(connecting.tokenPage == nil)
                        .help("Open GitLab’s page for making a token that can only read")
                }
            }
            if let found = connecting.found {
                GridRow {
                    Text(verbatim: found.name).font(.subheadline.weight(.semibold)).gridCellColumns(2).padding(.top, 6)
                }
                GridRow {
                    Text("Issues")
                    Picker("Issues", selection: $connecting.choice.isEverything) {
                        Text("Open and recently closed").tag(false)
                        Text("All").tag(true)
                    }
                    .labelsHidden()
                    .help("Recently closed is within \(GitLabClient.recentDays) days")
                }
                GridRow {
                    Text("With label")
                    TextField("", text: $connecting.choice.label, prompt: Text("Any"))
                }
                GridRow {
                    Text("In milestone")
                    TextField("", text: $connecting.choice.milestone, prompt: Text("Any"))
                }
                GridRow {
                    Text("Group by")
                    Picker("Group by", selection: $connecting.groupsByMilestone) {
                        Text("Milestone").tag(true)
                        Text("Nothing").tag(false)
                    }
                    .labelsHidden()
                }
            }
        }
        .textFieldStyle(.roundedBorder)
        .disabled(connecting.isBusy)
        Text(verbatim: connecting.status)
            .font(.callout)
            .foregroundStyle(connecting.isError ? AnyShapeStyle(.red) : AnyShapeStyle(.secondary))
            .fixedSize(horizontal: false, vertical: true)
            .frame(maxWidth: .infinity, minHeight: 32, alignment: .topLeading)
        HStack {
            if connecting.isBusy { ProgressView().controlSize(.small) }
            Spacer()
            Button("Cancel", role: .cancel, action: onCancel).keyboardShortcut(.cancelAction)
            Button(connecting.found == nil ? "Find Project" : "Connect") {
                connecting.finishAddress()
                connecting.go()
            }
            .keyboardShortcut(.defaultAction)
            .disabled(!connecting.canGo)
        }
        .onAppear { addressFocused = true }
    }
}

/// Whether tasks with the same names as issues about to be added are those
/// issues: when connecting, and at a refresh.
struct GitLabMatching: View {
    let matches: [GitLab.NameMatch]
    var onMatch: (_ isMatching: Bool) -> Void
    var onCancel: () -> Void

    var body: some View {
        VStack(alignment: .leading, spacing: 14) {
            Text(matches.count == 1 ? "Match 1 task that has the same name as an issue?"
                                    : "Match \(matches.count) tasks that have the same names as issues?")
                .font(.headline)
            Text("Matched tasks stay where they are and stand for their issues. Otherwise those issues are added as new tasks.")
                .fixedSize(horizontal: false, vertical: true)
            ScrollView {
                VStack(alignment: .leading, spacing: 4) {
                    ForEach(matches, id: \.item) { match in
                        Text(verbatim: "\(match.issue.key)  \(match.issue.title)").lineLimit(1)
                    }
                }
                .frame(maxWidth: .infinity, alignment: .leading)
                .padding(8)
            }
            .frame(maxHeight: 180)
            .background(.background.secondary, in: RoundedRectangle(cornerRadius: 6))
            HStack {
                Button("Cancel", role: .cancel, action: onCancel).keyboardShortcut(.cancelAction)
                Spacer()
                Button("Add as New") { onMatch(false) }
                Button("Match") { onMatch(true) }.keyboardShortcut(.defaultAction)
            }
        }
    }
}

/// Each value changed on both sides, with Keep Mine or Use GitLab's for
/// each, or for all. Those left alone stay as they are.
struct GitLabClashesView: View {
    let project: ChartProject
    let clashes: [GitLab.Clash]
    let fetched: GitLab.Fetched
    var onShow: (_ sheet: UUID, _ item: UUID) -> Void
    var onSettle: ([Int: Bool]) -> Void
    var onCancel: () -> Void
    /// By place in `clashes`: true for GitLab's, false for the chart's.
    @State private var choices: [Int: Bool] = [:]

    var body: some View {
        VStack(alignment: .leading, spacing: 14) {
            Text("Settle Clashes").font(.headline)
            Text("These changed both here and in GitLab. Until you choose, the chart keeps yours.")
            ScrollView {
                Grid(alignment: .leadingFirstTextBaseline, horizontalSpacing: 16, verticalSpacing: 8) {
                    GridRow {
                        Text("Task")
                        Text("")
                        Text("Keep Mine")
                        Text("Use GitLab’s")
                    }
                    .foregroundStyle(.secondary)
                    ForEach(clashes.indices, id: \.self) { index in
                        GridRow {
                            Button { show(index) } label: {
                                Text(verbatim: project.sheet(withID: clashes[index].sheet)?.chart.item(withID: clashes[index].item)?.name ?? "")
                                    .lineLimit(2)
                                    .frame(maxWidth: .infinity, alignment: .leading)
                                    .contentShape(Rectangle())
                            }
                            .buttonStyle(.plain)
                            .help("Show it on the chart")
                            Text(clashes[index].field.label).foregroundStyle(.secondary)
                            side(false, of: index)
                            side(true, of: index)
                        }
                    }
                }
                .frame(maxWidth: .infinity, alignment: .leading)
            }
            .frame(minHeight: 80, maxHeight: 340)
            HStack {
                Button("Keep All Mine") { chooseAll(false) }
                Button("Use All GitLab’s") { chooseAll(true) }
                Spacer()
                Button("Cancel", role: .cancel, action: onCancel).keyboardShortcut(.cancelAction)
                Button("OK") { onSettle(choices) }.keyboardShortcut(.defaultAction)
            }
        }
        .padding(20)
        .frame(width: 640)
    }

    private func side(_ isGitLabs: Bool, of index: Int) -> some View {
        let clash = clashes[index]
        let text = GitLab.text(isGitLabs ? clash.gitlab : clash.chart, of: clash.field, on: clash.sheet, in: project, with: fetched)
        let isChosen = choices[index] == isGitLabs
        return Button {
            choices[index] = isGitLabs
            show(index)
        } label: {
            Label {
                Text(verbatim: text).lineLimit(1)
            } icon: {
                Image(systemName: isChosen ? "largecircle.fill.circle" : "circle").foregroundStyle(.tint)
            }
            .frame(maxWidth: 170, alignment: .leading)
            .contentShape(Rectangle())
        }
        .buttonStyle(.plain)
        .help(Text(verbatim: text))
        .accessibilityLabel(Text(verbatim: (isGitLabs ? "Use GitLab’s: " : "Keep mine: ") + text))
        .accessibilityAddTraits(isChosen ? .isSelected : [])
    }

    private func show(_ index: Int) { onShow(clashes[index].sheet, clashes[index].item) }

    private func chooseAll(_ isGitLabs: Bool) {
        for index in clashes.indices { choices[index] = isGitLabs }
    }
}

/// File ▸ Review Changes for GitLab…: each changed issue and milestone with
/// what would change, old and new, and a tick for each. Sent by a button
/// saying exactly what it will do, which Return doesn't press, since other
/// people hear about it.
struct GitLabReviewView: View {
    @Bindable var reviewing: GitLabReviewing
    var onShow: (_ sheet: UUID, _ item: UUID) -> Void
    /// What to send, or nil to send nothing.
    var onAnswer: (GitLabReviewing.Chosen?) -> Void

    var body: some View {
        VStack(alignment: .leading, spacing: 12) {
            Text("Review Changes for GitLab").font(.headline)
            Text(verbatim: "What you’ve changed since \(reviewing.connection.name) was last refreshed. GitLab may email the people involved.")
                .fixedSize(horizontal: false, vertical: true)
            ForEach(reviewing.review.notes, id: \.self) { note in
                Text(verbatim: note)
                    .font(.callout)
                    .foregroundStyle(.secondary)
                    .fixedSize(horizontal: false, vertical: true)
            }
            ScrollView {
                Grid(alignment: .leadingFirstTextBaseline, horizontalSpacing: 16, verticalSpacing: 6) {
                    GridRow {
                        Text("Change")
                        Text("In GitLab")
                        Text("On the Chart")
                    }
                    .foregroundStyle(.secondary)
                    ForEach(reviewing.review.groups, id: \.first?.id) { offers in
                        GridRow {
                            Toggle(isOn: ticked(offers)) {
                                Text(verbatim: reviewing.title(of: offers)).fontWeight(.medium).lineLimit(1)
                            }
                            .gridCellColumns(3)
                            .padding(.top, 6)
                        }
                        ForEach(offers) { offer in
                            GridRow {
                                Toggle(isOn: ticked([offer])) { Text(verbatim: offer.label) }
                                    .padding(.leading, 20)
                                    .frame(maxWidth: .infinity, alignment: .leading)
                                value(offer.agreed, of: offer)
                                value(offer.value, of: offer)
                            }
                        }
                    }
                    if !reviewing.review.drafts.isEmpty {
                        GridRow {
                            Toggle(isOn: Binding(get: { reviewing.tickedDrafts.count == reviewing.review.drafts.count },
                                                 set: { reviewing.tickAllDrafts($0) })) {
                                Text("New issues, from tasks that have none").fontWeight(.medium)
                            }
                            .gridCellColumns(3)
                            .padding(.top, 6)
                        }
                        ForEach(reviewing.review.drafts) { draft in
                            GridRow {
                                Toggle(isOn: ticked(draft)) { Text(verbatim: draft.name).lineLimit(1) }
                                    .padding(.leading, 20)
                                    .frame(maxWidth: .infinity, alignment: .leading)
                                Text("None")
                                cell(GitLab.text(of: draft, in: reviewing.project))
                                    .onTapGesture { onShow(draft.sheet, draft.item) }
                            }
                        }
                    }
                }
                .padding(10)
                .frame(maxWidth: .infinity, alignment: .leading)
            }
            .frame(minHeight: 120, maxHeight: 380)
            .background(.background.secondary, in: RoundedRectangle(cornerRadius: 6))
            HStack {
                Button("Tick All") { reviewing.tickAll(true) }
                Button("Untick All") { reviewing.tickAll(false) }
                Spacer()
                Button("Cancel", role: .cancel) { onAnswer(nil) }.keyboardShortcut(.cancelAction)
                Button(reviewing.sendTitle) { onAnswer(reviewing.chosen) }.disabled(!reviewing.isAnythingChosen)
            }
        }
        .padding(20)
        .frame(width: 640)
    }

    private func ticked(_ offers: [GitLab.Offer]) -> Binding<Bool> {
        Binding(get: { reviewing.isTicked(offers) }, set: {
            reviewing.tick(offers, $0)
            if let offer = offers.first { onShow(offer.sheet, offer.item) }
        })
    }

    private func value(_ value: JSONValue, of offer: GitLab.Offer) -> some View {
        cell(GitLab.text(value, of: offer.field, on: offer.sheet, in: reviewing.project))
            .onTapGesture { onShow(offer.sheet, offer.item) }
    }

    private func ticked(_ draft: GitLab.Draft) -> Binding<Bool> {
        Binding(get: { reviewing.tickedDrafts.contains(draft.id) },
                set: {
                    if $0 { reviewing.tickedDrafts.insert(draft.id) } else { reviewing.tickedDrafts.remove(draft.id) }
                    onShow(draft.sheet, draft.item)
                })
    }

    private func cell(_ text: String) -> some View {
        Text(verbatim: text)
            .lineLimit(1)
            .help(Text(verbatim: text))
            .frame(maxWidth: 180, alignment: .leading)
            .contentShape(Rectangle())
    }
}

/// A dashed outline where GitLab has each thing a list is about, behind the
/// items, joined to its item when they stand apart: by an arrow when the
/// change is waiting to be sent. On the canvas alone, and only while the
/// list is open.
struct GitLabOutlineLayer: View {
    let outlines: [GitLab.Outline]
    let chart: ChartModel
    let metrics: ChartMetrics

    private static let color = Color(red: 217 / 255, green: 119 / 255, blue: 6 / 255)

    var body: some View {
        Canvas { context, _ in
            for outline in outlines {
                guard !metrics.folding.isHidden(outline.item), let item = chart.item(withID: outline.item) else { continue }
                let there = outline.rect(for: item, metrics: metrics), here = metrics.rect(for: item)
                let shape = item.kind == .milestone ? Self.diamond(in: there) : Path(roundedRect: there, cornerRadius: 4)
                context.fill(shape, with: .color(Self.color.opacity(0.1)))
                context.stroke(shape, with: .color(Self.color), style: StrokeStyle(lineWidth: 1.5, dash: [6, 4]))
                let gap = max(here.minX - there.maxX, there.minX - here.maxX)
                guard gap >= 6 else { continue }
                // Short of the handles the item has when it's selected, if
                // there's room.
                let clear: CGFloat = gap >= 30 ? 16 : 0
                let isLater = here.minX > there.maxX
                let tip = CGPoint(x: isLater ? here.minX - clear : here.maxX + clear, y: here.midY)
                var join = Path()
                join.move(to: CGPoint(x: isLater ? there.maxX : there.minX, y: here.midY))
                join.addLine(to: tip)
                context.stroke(join, with: .color(Self.color), lineWidth: 1.5)
                guard outline.isGoing else { continue }
                let back: CGFloat = isLater ? -7 : 7
                var head = Path()
                head.move(to: tip)
                head.addLine(to: CGPoint(x: tip.x + back, y: tip.y - 3.5))
                head.addLine(to: CGPoint(x: tip.x + back, y: tip.y + 3.5))
                head.closeSubpath()
                context.fill(head, with: .color(Self.color))
            }
        }
        .frame(width: metrics.contentWidth, height: metrics.contentHeight)
        .allowsHitTesting(false)
        .accessibilityHidden(true)
    }

    private static func diamond(in rect: CGRect) -> Path {
        var path = Path()
        path.move(to: CGPoint(x: rect.midX, y: rect.minY))
        path.addLine(to: CGPoint(x: rect.maxX, y: rect.midY))
        path.addLine(to: CGPoint(x: rect.midX, y: rect.maxY))
        path.addLine(to: CGPoint(x: rect.minX, y: rect.midY))
        path.closeSubpath()
        return path
    }
}
