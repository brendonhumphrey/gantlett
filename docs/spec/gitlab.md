GitLab
==========================
**Status: stages 1 and 2 are built on both platforms: connecting, refreshing, settling clashes, and the inspector's groups** (the port's `model/GitLab`, `net/GitLabClient`, `ui/GitLabSync`, and `ui/GitLabDialogs`; the Mac's `GitLab.swift`, `GitLabClient.swift`, `GitLabSync.swift`, and `GitLabViews.swift`). So are reviewing changes and sending them, creating issues from tasks, the outlines on the chart of where GitLab has things, and nesting. Not built on either: the rest of stage 3 (several projects on one chart, and blocking links). It rests on `external-ids.md`, which has to come first. Checked against GitLab's public documentation and gitlab.com's GraphQL schema in December 2026, and in part against a Community Edition 19.5.11 server: see "Checked against a real server". The server it's built against first is GitLab Community Edition 19.5, self-hosted; see "What each server can do".

A chart can be made from a GitLab project's issues, refreshed as they change, and its changes sent back once the person has looked them over. Two rules shape the rest:
- **Nothing reaches GitLab without being reviewed.** Dragging a bar is thinking aloud. Issues are other people's work, and GitLab emails them about it.
- **The app talks straight to the server.** There is nothing of ours in between, which is much of the point for somebody hosting their own.

In stages, each useful by itself:
1. **Read.** Connect, fetch, refresh. No writing at all, asking for a token that can only read.
2. **Write.** Review and push names, dates, assignees, milestones, and closing; then creating issues from tasks.
3. **More of the plan.** Parent and child items, several projects on one chart, then blocking links, which Community Edition doesn't have.

Gitea comes after stage 2, to show the design isn't shaped like GitLab.

Connecting
--------------------------
**File ▸ Connect to GitLab…** asks for the project's address, as copied from a browser, and a personal access token, with a button that opens the server's own page for making one with the scope filled in: `read_api` for stage 1, `api` to push. Then what to fetch:
- **Issues**: open and recently closed (the default, closed within 30 days), or all; optionally only those with a label or in a milestone. The number that would come is shown before anything does. Above 1,000 it asks for a narrower choice.
- **Group by**: Milestone (the default) or Nothing.

It makes a new tab, named after the project, leaving the one in front alone. If tasks already drawn have the same names as issues, matching them is offered then (`external-ids.md`); when everything matched is on one tab, that becomes the connection's tab and no other is made. Connecting to a project the document is already connected to is refused, since it would add every issue twice, unless nothing on the chart stands for it any more, when the new connection replaces the old. The token is saved only once the issues have been read with it.

A token first, since OAuth needs an administrator to register the app on every self-hosted server. GitLab's device sign-in (17.9 and later) could join it for gitlab.com.

**Safety.** A chart file can come from anybody, and holds a server's address:
- Opening one contacts nothing. Only Refresh, Push, and Connect do.
- A token is sent only to the server it was given for (scheme, host, and port), and never along a redirect to another. A file naming a server the person has no token for asks for one, showing the address.
- `https`, or `http` after a warning that the token can be read on the way. Certificates are the system's business: a private authority is trusted by adding it there, not by a switch here. macOS allows an app `http` only to a server on the local network, so elsewhere the Mac asks for `https`, and it asks the person's permission the first time a server is on their own network.
- An issue's page is opened only if its address is on the connection's own server.
- Names from GitLab are text, wherever they're shown.

What becomes what
--------------------------

| GitLab | Chart | Pull | Push |
|---|---|---|---|
| Issue | Task | Yes | Stage 2 |
| Title | Name | Yes | Yes |
| Start date | Start | Yes | 19.1, or see "Start dates" |
| Due date | Last day | Yes | Yes |
| Closed | 100% complete | Yes | Yes |
| Checklist in the description | % complete while open | Yes | No |
| Assignees | Allocated resources | Yes | One only, on the Free tier |
| Milestone | Summary holding its issues | Yes | Moving a task between them |
| Milestone's due date | Milestone, last in that summary | Yes | Yes |
| "Blocked by" | Finish-to-start link | Stage 3 | Stage 3, Premium and Ultimate only |
| Parent and child items | Nesting: an issue holding tasks is a summary | Yes | Moving a task between issues |
| Description | Nothing; a new issue starts with the task's notes | No | At creation only |
| Labels, weight, time tracking, iterations, epics, comments | Nothing yet | No | No |

**Dates.** GitLab's due date is the last day of work and a task's finish is the midnight after, so `due` is the finish less a day, and a one-day task has the same start and due. Dates are plain days with no time zone, on both sides. What an issue lacks is guessed (`external-ids.md`), and never offered back:
- Due only: it ends then, five working days long.
- Start only: it starts then, five working days long.
- Neither: five working days from its milestone's start date, or from today.
- Due before start: one day, on the due date, and listed in the result.

**Start dates** can be set through the REST API only from GitLab 19.1. Before that the GraphQL API's work items have them (`startAndDueDateWidget`), if the server is new enough for issues to have start dates at all. Where there's no way to set one, starts stay on the chart and count as a value GitLab can't hold, and the review says so once, not on every line. GitLab can also work a date out from an item's children (`rollUp`); such a date is read and never pushed.

**Progress.** A closed issue is 100%. An open one takes its checklist's share done (`task_completion_status`), or with no checklist keeps the chart's figure, which GitLab has nowhere to put. A reopened issue with no checklist goes back to 0%. A checklist is followed until somebody types a figure over it, which then stays and is never a clash. An open issue whose checklist is all ticked shows 100% without that being an offer to close it. Taking a task to 100% closes its issue, ticked in the review like any other change and on a line of its own ("Close #42"), so it can be seen and left out. Taking a closed one below 100% offers to reopen it, unticked, since that's as often a correction to the plan as a decision to start the work again.

**People.** Each assignee becomes a resource named as in GitLab, referring to the user, at 100%. An existing resource with exactly that name is offered as the same person when connecting. Allocating a resource that isn't a GitLab user is the chart's own business and is never pushed. GitLab's Free tier allows one assignee, so there a task with several sends the first of them, and the review names who isn't sent. The rest stay on the chart as a value GitLab can't hold.

**Milestones.** Two objects stand for each: the summary, and the diamond holding the due date (`part` = `due`), since a summary's own dates come from what it holds. The diamond is named after it ("Beta due"), and there is none for a milestone without a due date. Only milestones that hold a fetched issue are drawn. Issues with no milestone are left outside. Dragging a task into another milestone's summary, by any of the ways of grouping, is a change of milestone, to that of the nearest summary round it that has one, so a person's own sub-groups inside a milestone are theirs to make. Milestones belonging to a group rather than the project are read and not pushed.

**Nesting.** GitLab has tasks as well as issues, and in Community Edition an issue can hold tasks and nothing else can hold anything: not a task in a task, nor an issue in an issue. So:
- An issue holding tasks is a summary with them inside it, itself inside its milestone's. It keeps its name and milestone in step with GitLab. Its dates, progress, and people are not compared or shown while it's a summary, which works its dates out from what it holds; GitLab keeps its own. With its last task gone it's a task again, with the dates, state, and people GitLab last had for it.
- A task goes where its issue goes, so its own milestone isn't compared while it's inside one. Taken out, it goes to its own milestone's summary, or outside them all.
- Dragging a task into another issue, or out of one, is a change of parent: that of the nearest issue round it, so a person's own groups inside an issue are theirs to make. Only a summary can hold anything on the chart, so an issue that holds no tasks yet can't be given its first one there; that's done in GitLab, and the next refresh nests it.
- An issue drawn inside another issue is the chart's own doing. It's never sent, and the review says so when there's something else to send.
- A task whose issue isn't on the same tab, or that a link ties to its issue (a summary can't be linked to its own contents), stays where it is, and that's no change to send. If the issue arrives later, the task goes in it.
- A chart from before nesting has its tasks put in their issues by the next refresh.
- Group by Nothing means a flat list, with no nesting either.
- A new task drawn inside an issue is made as one of GitLab's tasks, then put in it.

A connected object that's one of GitLab's tasks has `type` = `task` among its agreed values, and its issue's ID as `parent`.

**Layout.** The first fetch lays tasks out by milestone (by due date, undated last), then start, one to a row, an issue's tasks straight after it. After that rows are the chart's: a refresh moves nothing up or down, and puts new issues at the foot of their milestone's summary.

**Links** (stage 3). GitLab has one kind, blocking, which the documentation gives to Premium and Ultimate. It means finish to start; the other three types, and lag, stay on the chart. On the Free tier links are still drawn and scheduled, just never sent, and never sent as "relates to", which means something else. `relates to` is not read. Which pairs were agreed is remembered on the blocked issue's reference, so a link removed on either side is known from one that was never there. A link to an issue that isn't on the chart is counted in the result, not drawn.

A link that arrives can contradict the dates that came with it. The dates are GitLab's word and are drawn as given; the port, which holds every link to its floor on every edit, will move such a task as the refresh lands. The result lists what moved and why, and it is a change waiting to be pushed, like any other.

Refreshing
--------------------------
**File ▸ Refresh from GitLab** refreshes every connection; on a tab's menu, only those with something on that tab. Never on its own to begin with. It reads everything the connection asks for, plus every issue already on the chart, so one that's been closed or relabelled out of the choice is still updated rather than lost. The document stays usable while it runs, and what comes back is settled against the chart as it is *then*, as one undoable step.

A strip between the tabs and the canvas says how it's going, with Cancel (and goes while a sheet waits for the person's answer, nothing being under way then), and then only what happened: "6 updated, 2 added, 1 clash". Each part selects its tasks, bringing their tab forward. It stays until closed or the next refresh. `lastRefreshed` is recorded only along with a change, so a refresh that finds nothing leaves the document unedited.

- **Clashes** are listed with both values, and Keep Mine or Use GitLab's for each, or all, as one undo step; any left unchosen stay as they are, and the next refresh finds them again. On the chart GitLab's dates show as an outline behind the bar while the list is open (see Outlines).
- **Gone.** GitLab says "not found" both for a deleted issue and for one the token can't see, so nothing is deleted from the chart. The task stays, marked as not found in the inspector, with Disconnect and Delete there. An issue moved to another project says where to (`moved_to_id`), and is named as moved.
- **Deleting a connected task** never touches its issue. The issue is remembered as dismissed, in the connection's `options` (`dismissed`, a list such as `issue/4211`), so a refresh doesn't bring it back; pasting back what was cut forgets that, disconnecting a task counts as dismissing its issue, and deleting a whole tab dismisses nothing; the connection's group in the chart's inspector says how many there are, and brings them back.

Slippage is a baseline and a refresh: set one, refresh a fortnight later, and the marks show it. Nothing new is needed.

Pushing
--------------------------
**File ▸ Review Changes for GitLab…** opens a sheet listing each issue with what would change, old and new, ticked except as said above, and under "New issues", unticked, tasks that have no issue: those inside the connection's milestones, on any tab, and any on the tab its new issues land on, so one beside issues that have no milestone can be sent too. A new issue shows the dates, people, and milestone it would be made with. While it's open the chart shows each ticked change of dates as an outline where GitLab has it now, joined to where it's going (see Outlines). The button says exactly what it will do: "Update 12 Issues and Create 2". Return doesn't press it, since other people hear about it. Opening the sheet asks the server what it can take (its version and tier), so a change it can't is said once above the list rather than offered: starts before 19.1, all but the first assignee on the Free tier, a group's milestones, and anything not found when last refreshed. Warnings sit above it: what this server or tier can't take, and that GitLab may notify people.

**Outlines.** While the clash list or the review is open, the canvas draws a dashed outline where GitLab has each thing whose dates are at issue:
- It's the item's own shape at GitLab's dates, a little taller than its bar so it shows behind one that covers it. When the two stand apart in the row, a line joins them, with an arrowhead towards the chart's dates for a change waiting to be sent.
- A date that isn't at issue is the one last agreed. One GitLab has none of is left to the bar's own length; with neither there's no outline, nor for a new issue, which GitLab doesn't have yet. In a review the outline is where GitLab has it as of the last refresh, whichever of its dates is ticked, and goes when neither is.
- Clicking a row, ticking it, or choosing a side selects its task and brings it, with its outline if both fit, to the foot of the canvas, clear of the list over the middle, whichever tab it's on.
- They're the canvas's alone: never saved, copied, printed, or exported.

Then, one issue at a time:
1. Read it again. If a field being sent no longer holds the agreed value, it's a clash: skip that field, and list it.
2. Send only the ticked fields that changed, never the whole issue, and all of them in one request. GitLab refuses a due date before the start date it holds at that moment (`400`), so a task moved earlier can't have its dates sent one after the other.
3. Compare the issue that comes back with what was sent. GitLab leaves out what the token's role may not change and still answers `200`: a Guest's new dates and assignees are dropped without a word, while the title of an issue they wrote, and closing it, go through. A field that didn't take is a failure, saying the token's role may not allow it.
4. Then, if its parent is to change, send that, which is a request of its own (GraphQL). It was read with the rest in step 1.
5. Record the new agreed values at once, for the fields that took, so stopping halfway leaves a true record. They go into every state in the undo history (`external-ids.md`), and the document then needs saving.

The strip says what came of it ("3 sent, 1 clash, 1 not sent", each selecting its tasks), and under that each reason once, with the issues it's true of. Clashes are settled from there, as a refresh's are.

- **Between 1 and 2 somebody can still get in.** GitLab 19.7 closes that for the title and description with `lock_version`, which is sent when the server gave one. Dates have no such guard, and the gap is a fraction of a second.
- **A failure** doesn't stop the rest, except one that would fail them all (signed out, forbidden, server gone). The result lists each with its reason in plain words and leaves it waiting.
- **What's sent goes by the ID.** An issue is asked for by its number, which is the file's word, so one that comes back with another ID isn't changed.
- **A redirect is never followed with a change.** Projects are addressed by number, which no rename redirects.
- **A token that can only read** is refused with `403` and `insufficient_scope`: the person is asked for one with the `api` scope, and the same issue is tried again.
- **No answer to a change** doesn't mean it wasn't made, so that's what is said, and it ends the push. The next refresh settles it.
- **Creating** sends the task's name, dates, people, and milestone, and its notes as the description. From then on the task stands for the issue, in every state of the undo history that has the task. Its description isn't followed after that, either way. A task that's done is made open, and closing it is offered in the next review.
- **A new task in an issue** takes two requests. If the second fails, the task has been made and stands for it, and being put in its issue is a change still waiting: it's never made twice.
- **Notes aren't orders.** GitLab carries out a line of a description such as `/close` or `/assign @somebody`, with the rights of whoever's token it is, and a chart's notes can be anybody's. Such a line is sent with a backslash before it, which reads the same and does nothing.
- **Creating is never retried by itself.** If the answer is lost, or the push is cancelled while waiting for it, the issue may exist, and that's what is said. The next refresh finds it, and offers to match it by name (`external-ids.md`) before it adds anything. Until then, a task isn't sent if GitLab was given an open issue with the same name in the last day that the chart doesn't know of.
- **Push by person only**: not the assistant, MCP, App Intents, or on a timer.

Talking to the server
--------------------------
REST (`/api/v4`), addressing the project by its number, since most calls to a renamed project's old path are refused. GraphQL only where REST can't: nesting, which REST never mentions (and start dates before 19.1, not built). Which issue holds each task is asked for after the issues, a hundred at a time. A server that won't say leaves the tasks where they are and still brings the rest. GraphQL answers `200` to a refusal, giving the reason in `errors`, either beside the data or inside the mutation's answer. A connection finds out what it can do when made and on each refresh, from `GET /metadata` (its `version`, `enterprise`, and from 19.6 `plan`), and otherwise from being refused.

- "Recently closed" asks for what was closed and has changed in the last 30 days, then drops what was closed before that, so the number shown before fetching can be a little high.
- A fetch that fails part way brings nothing, since what was missing would read as not found.
- A redirect within the server (a renamed project) is followed; one to anywhere else is an error.
- Lists come a hundred at a time. Everything is read each time rather than what changed since: a thousand issues is ten requests, and "changed since" misses what was deleted.
- One request at a time, ten seconds to connect, thirty to answer (on the Mac, where the two can't be told apart, thirty for either), and Cancel throughout. `429` waits as long as `Retry-After` says, visibly.
- `401` asks for the token again. `403` names the permission missing.
- Log addresses and statuses, never tokens, titles, or names.

On the platforms: `URLSession` and the Keychain; `QNetworkAccessManager` and QtKeychain, without which the port says why it can't connect, as the assistant does. The mapping and settling are model code, taking what was fetched as values and returning an edit, so they're tested without a network. The iPad can connect, refresh, and push once it can edit; until then it has no command for them.

What each server can do
--------------------------

| | Community Edition 19.5 | Otherwise |
|---|---|---|
| Set start dates through REST | Yes | From 19.1 |
| Several assignees | No, one | Premium and Ultimate |
| Blocking links | No | Premium and Ultimate |
| Parent and child items | Yes, through GraphQL | Issues with tasks on every tier; epics on Premium and Ultimate |
| Guard on a changed title (`lock_version`) | No: step 1 of a push is the only check | From 19.7 |
| Names its plan in `/metadata` | No, but `enterprise` is false, which is enough | From 19.6 |

So on Community Edition the links between tasks live only on the chart. They schedule it there, and the dates they lead to are what's pushed. The connection's settings say so once, rather than each review.

In the inspector
--------------------------
A connected object's Schedule tab has a GitLab group, above Lock: its number as a link to its page, what the chart has changed since the two were last the same ("Changed here, not in GitLab:", then "Due date: 14 Jan 2027 → 21 Jan 2027" on a line each), whether it was found when last refreshed, and Disconnect. What's listed is what a push would offer, from the same function (`GitLab::pending`, `GitLab.pending`), so nothing the chart made up or works out for itself appears. The link opens only a page on the connection's own server, since a file can hold any address; otherwise the number is plain text.

The chart's inspector (empty canvas) has a GitLab group for each connection with something on the tab, or whose new issues land there: its name; which issues a refresh brings in (open and recent, or all; a label; a milestone); how many things removed from the chart are being left out, with Bring Them Back, which the next refresh acts on; and Disconnect Everything, which forgets the connection on every tab and leaves the objects as an ordinary plan. Each is one undo step. A narrower choice takes nothing off the chart.

An issue whose milestone has nothing standing for it on the chart (its summary was disconnected or deleted) isn't counted as taken out of that milestone, so disconnecting a summary doesn't offer to clear the milestone of every issue inside it. Nothing marks a connected task on the canvas, and nothing about GitLab is printed or exported.

Tests
--------------------------
Both platforms, same fixtures, in the shape of GitLab's JSON (`samples/gitlab/`, read by both suites; written from its documentation, to be replaced by a real server's answers): each row of the mapping in each direction; each kind of missing date; closed, reopened, and checklists; one assignee and several; moves between milestones and into a sub-group; a refresh twice over changing nothing the second time; a pushed chart refreshing to nothing; every settling row; a push that half fails; a push answered `200` with nothing changed; a lost answer to a create; paging; a token never following a redirect. A stub server stands in for GitLab. A run against a real one is by hand, against a scratch project (`GANTLETT_LIVE_GITLAB`, `tst_gitlab livePush liveCreate liveNest` on the port; the last two leave closed issues behind).

Checked against a real server
--------------------------
On Community Edition 19.5.11, with a project's access token:
- **Role.** Planner is enough for everything a push sends, milestones included. The token's scope says nothing about its role. A Guest can create an issue with dates and an assignee, but its later changes to them are dropped (see "Pushing"), and making a milestone is refused with `403`.
- **Dates.** REST reads and sets `start_date` and `due_date`; null and an empty value both clear either. A due date before the start is refused with `400`, so an issue back to front can only be an old one.
- **Assignees.** Of several sent, the first is kept and the rest dropped, with `200`. An empty list, or `[0]`, clears it.
- **Milestone.** Null and `0` both take an issue out of one. A milestone's own due date is cleared by an empty value.
- **Links.** `blocks` is refused with `400`; `relates_to` works, and doesn't change the issue's `updated_at`.
- **A push.** A name and both dates in one request, moved a month earlier and back; a refresh after each finds nothing, and so does undoing past it and pushing again.
- **Creating.** An issue made with dates and notes stays open though its notes have a `/close` line, escaped; a search by title finds it at once; and it closes from the chart.
- **Nesting.** REST lists tasks among the issues (`issue_type` `task`), changes them, and makes them, but never says what holds them. GraphQL's work items have the same IDs as REST's issues. A task goes in an issue, and an issue in a task or in an issue is refused. A task can go in a closed issue, closing an issue leaves its tasks open, and a task can have no milestone though its issue has one. An issue's own dates aren't worked out from its tasks'. Planner is enough.
- **`updated_at`.** Moving or redating a task doesn't change its issue's.
- **Kinds.** Issues and tasks have both a start date and a place in a hierarchy; incidents have no dates.

Still to check:
- Whether issues from REST carry `start_date` before 19.1, when it became settable, and which versions let an ordinary issue have one.
- What a token that can only read is told when it tries to change a parent. A `403`, or a `200` with an error, are both handled, but only the first asks for another token.

Decided
--------------------------
- **Issues are grouped by milestone** unless the person chooses otherwise when connecting.
- **An issue with no dates is guessed at five working days**, from its milestone's start or from today, and the guess is never pushed.
- **Finishing a task closes its issue**, through the review like everything else.

Still open: **the oldest GitLab supported.** Suggested: 19.1 to push, for start dates, with older ones allowed to read. That would drop the GraphQL route for start dates altogether.
