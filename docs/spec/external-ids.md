External IDs
==========================
**Status: partly built.** Both apps keep unknown keys at every level. Both have connections, references, one object each, the settling table, dismissals, and name matching (the port's `model/External` and `model/GitLab`; the Mac's `External.swift` and `GitLab.swift`). So is undoing past a push (`Document::amendHistory`; on the Mac, where undo states are held in closures, `HistoryAmendments` makes the change to each as it's put back). Merging an import is built on both (`FileImport`). Not built on either: telling the person about duplicates. When a part lands, drop it from this line.

A task can remember what it stands for somewhere else: an issue in GitLab, or a row in an imported plan. That one fact is what refreshing from a tracker, pushing changes back, and merging an import all rest on. This file covers the ID, what's remembered beside it, and how differences are settled. What a GitLab issue becomes on the chart is in `gitlab.md`.

First: unknown keys survive
--------------------------
**A build that opens a file and saves it keeps every key it doesn't recognise**, on the project, each tab, chart, object, link, resource, and marker. Otherwise opening a connected chart in an older build and saving it strips the IDs, and the next refresh, recognising nothing, adds every issue a second time.
- The port does this (each `source`).
- The Mac does too: each saved type holds what it doesn't know in `unknown` (`UnknownKeys`) and writes it back. Those types encode by hand, so a new property needs its line in `encode(to:)` as well. **A Mac build with this has to ship before anything writes an external ID.**
- Copying an object carries its unknown keys, as it carries the rest of it, except `external` (see "One object each").
- No format version bump: an ID is an optional key like any other. Builds from before this rule still strip it, so nothing may assume an ID is there because it once was (see "Finding lost IDs").

What's stored
--------------------------
**A connection** is somewhere objects come from. The project lists them, shared by its tabs, as `connections`, written only when there are any:

| Key | Holds |
|---|---|
| `id` | A UUID, which objects refer to |
| `kind` | `gitlab`, later `gitea`, `github`, and so on; or `file`, for an imported plan |
| `name` | What the person sees ("gantlett on gitlab.example.com") |
| `server`, `project`, `projectPath` | For a tracker: its base address, its own numeric project ID, and the path for display (a path can be renamed; the ID can't) |
| `options` | Kind-specific choices: what to fetch, how to group |
| `lastRefreshed` | When, for display only |

**Never a token, a password, or a user name of the person's own**, since a chart is a thing people send each other. A token lives in the Keychain, or the desktop keyring on the port, under the server's address.

**A reference**, `external`, on an object or a resource:

| Key | Holds |
|---|---|
| `connection` | The connection's `id` |
| `kind` | What it is there: `issue`, `milestone`, `user`, `row`… |
| `id` | Its permanent ID there, as text. For GitLab the global `id`, not the `#42` number, which changes if an issue moves project |
| `key`, `url` | How people refer to it (`#42`), and its page |
| `part` | Only when two objects stand for one thing: a milestone's summary and its diamond (`gitlab.md`) |
| `synced` | The values last agreed (next section) |
| `notFound` | `true` once the other side has said there's no such thing; dropped when it turns up again |

`connection` + `kind` + `id` + `part` is what must match for two things to be the same. The name never is: a plan with two tasks called "Testing" is ordinary.

A key or kind a build doesn't know is kept and ignored. A reference to a connection the project doesn't list is kept too, and does nothing.

One object each
--------------------------
In one project, a thing elsewhere has at most one object standing for it, or two objects would push different dates to one issue. So a copy is a new, unconnected object: a paste, a duplicate, and every object in a duplicated tab drop their references. The exception is a cut and paste: a pasted object keeps its reference if its connection is in the project and nothing else there holds the same one. (The Mac has no Cut for objects, so every paste there is a copy.) A file that breaks the rule opens as it is, with the later duplicates treated as unconnected and the person told.

Resources are the same within each chart, since a chart has its own resources. So a duplicated tab's resources keep their references.

What was agreed
--------------------------
`synced` holds each shared field's value when the two sides last matched, in the other side's own terms (`"due": "2027-01-14"`), so it reads the same whatever the chart does with it. With the chart's value now (**C**), the other side's now (**T**), and the agreed one (**A**), every field settles on its own:

| Chart | Tracker | Then |
|---|---|---|
| C = A | T = A | Nothing |
| C = A | T ≠ A | Take T, and agree on it |
| C ≠ A | T = A | Keep C: a change waiting to be pushed |
| C ≠ A | T ≠ A, C = T | Agree on it |
| C ≠ A | T ≠ A, C ≠ T | **A clash**: keep C, and ask |

- **A clash is per field.** Somebody renaming an issue while you move its dates isn't one.
- A clash doesn't stop the rest. Until it's settled A stays as it was, so it's found again next time, never quietly resolved.
- **Guessed values.** Something fetched without dates still has to be drawn somewhere. What was made up for it is kept as `synced.guessed`, and a chart value equal to the guess counts as unchanged, so a guess is never offered to anybody as a change. Moving the task makes it real. A value the chart couldn't show as given is a guess in the same way: a due date on a Sunday, on a task whose people don't work Sundays, is drawn as the Friday. A date held back by a link isn't, since that's a real difference.
- **Values the other side can't hold** (a second assignee where only one is allowed) stay on the chart and count as neither a change nor a clash.
- **Values the chart works out** aren't compared: a summary's span, an effort-driven task's length in the direction it's derived.

Undo
--------------------------
- **A refresh is an edit.** One undo step, taking the agreed values with it, so undoing one puts the chart and A back together and the next refresh offers the same changes again.
- **A push isn't.** It changes nothing on the chart, and can't be taken back by ⌘Z. The agreed values it records are written into *every* state in the undo history that holds that reference. Otherwise undoing past a push brings back an old A, and the next refresh reads the person's own undo as the tracker's news and reverses it. Done this way, undoing past a push leaves the older dates as a change waiting to be pushed, which is what it is.
- Pushing marks the document as needing a save.

Finding lost IDs
--------------------------
A chart whose IDs were stripped, or one drawn by hand before the tracker existed, can be matched up: before a refresh would add things, objects with no reference are compared with what's about to be added. If any has exactly the same name as exactly one of them, the person is offered "Match 14 tasks that have the same names?", with the list. Both when connecting and at any refresh. Never done without asking, and a name that appears twice on either side isn't offered.

Merging an import
--------------------------
The same machinery lets a plan be imported again. An imported file (CSV, MSPDI, or an Excel workbook) becomes a connection of kind `file`, and each row's object a reference of kind `row`.

**What identifies a row** is its ID: MSPDI's `UID`; in a table, a `Unique ID` (or `Issue key`) column if there is one, and otherwise the ID column. MS Project's own ID is a row's place in the list, which changes as rows are added above it, so a unique one beside it is preferred. Predecessors go on naming the ID column. Every imported row needs an ID, and one of its own. If any lacks one or repeats one, nothing is remembered and importing replaces the chart as it always has, saying which row it was, so that it can be put right. A row left out for having no dates doesn't count. A picture has no rows to come back to, so it's never a connection.

**The connection** belongs to the tab that was imported into: each import makes its own, even of the same file, since one row stands for one object. It holds the file's name as `name` and, for a workbook, the sheet's as `options.sheet`. It never holds the file's folder, which would tell whoever is sent the chart about the sender's computer. Where the file is, is remembered on this machine (on the Mac, a security-scoped bookmark in the app's settings; on the port, its path in `QSettings`; for the last 50 connections).

**Asking.** File ▸ Import… into a chart with rows from an earlier import asks Update or Replace, first saying what an update would do ("4 would change, 2 would be added, and 1 isn't in the file any more. 2 changes of yours would be replaced by the file's"). File ▸ Update from “Plan.xlsx” reads the same file again without the panel, and without asking, being undoable; it asks for the file if it isn't where it was, or if this machine never knew. Nothing is read until one of these is chosen. A chart with no such rows is replaced on the usual terms.

**When it looks like another plan**, Replace is offered first, and Update from asks after all: when fewer than half the rows that matched still have a similar name, or none matched. MS Project can renumber a `UID` it has freed, and an ID that is only a row number means nothing once rows move. Names are similar when, ignoring case and punctuation, at least half the words of the shorter are in the longer. The name compared is the one the file last gave, so renaming on the chart doesn't count.

**What's compared**, each settling on its own by the table above, except that a clash takes the file's value and is listed in the result, since the person has just chosen the file:

| `synced` | Holds |
|---|---|
| `name`, `notes` | Text |
| `kind` | `task`, `milestone`, or `summary` |
| `parent` | The ID of the row it's in |
| `start`, `finish`, `deadline`, `baselineStart`, `baselineFinish` | Days; the finish is the last day worked |
| `complete`, `work` | Percent, and hours |
| `resources` | Names, sorted |
| `predecessors` | IDs and types (`3FS`), sorted. Lag isn't there, the dates holding it |
| `marker:<name>` | `true`, or the level; `note:<name>` its note |

- An empty value isn't written, and a missing one reads as empty.
- **A column the file doesn't have isn't compared**, so notes written on the chart survive a file without any, and removing a column doesn't empty it on the chart. One that appears later is compared with empty.
- What the chart works out isn't compared: a summary's dates and progress, and an effort-driven task's finish.
- A value the chart shows differently from the file once it's settled (a start on a day nobody on the task works, or a date held back by a link) is a guess, as above, so the same file again changes nothing. Unlike a tracker's, that's any difference: nothing is sent to a file, so there's no change to offer.
- Dates settle one by one, so a start moved on the chart can pass a finish changed in the file. The date the file changed is kept, and the bar is a day long on it.
- Colours, styles, rows, and everything else about an object are the chart's own. So are links to, and people on, anything that isn't from the file.

**What an update does otherwise:**
- A new row is added inside the row it's in, beneath the nearest row above it in the file that's on the chart, making room rather than covering anything. Order changed in the file isn't followed.
- A row that's gone leaves its task, marked `notFound` and listed. One left out for having no dates is left as it is, and isn't said to be gone.
- A row whose task was deleted from the chart isn't brought back. It's among the connection's `dismissed`, as an issue is, and the chart's inspector says how many there are, with Bring Them Back.
- A row whose object has been moved to another tab isn't added again, and is left alone there.
- Resources, by name, and markers are added when new. One already on the chart keeps its own availability, calendar, and look.
- It's one undo step, named "Update from Import", taking the agreed values with it. An update that finds nothing new makes no step and leaves the document as it was.

**The result** is a strip above the canvas, as a refresh's is, saying what was updated, added, taken over a change made here, and not in the file, each selecting its tasks, with what was taken over listed ("Prototype: finish 20 Jan → 23 Jan"). After a first import it appears only to say what the person wouldn't otherwise know: rows left out for having no dates, or why the file can't be updated from. Undoing the import takes the strip away.

**Replace** makes a new connection and drops the old one, unless something on another tab is still from it.

The assistant and gantlett-mcp import by the same code, but always replace, and what they import isn't a connection: they're given text, not a file there's any going back to, and can't set references.

Who can touch them
--------------------------
- **The assistant, gantlett-mcp, and App Intents** can edit a connected task like any other, and it becomes a change waiting to be pushed. None can push, refresh, connect, or set or clear a reference.
- **Free and Pro.** Connecting, refreshing, and pushing are meant to be Pro. Keeping, showing, opening the page of, and removing a reference are not: a connected chart opens, edits, and saves completely in any copy of Gantlett.

Tests
--------------------------
Both platforms, same fixtures: the whole settling table, for each field; unknown keys surviving a save at every level of the file; copy, cut and paste, and duplicated tabs; undoing past a refresh and past a push; guessed values not offered; a duplicate reference in a file; name matching with repeated names.
