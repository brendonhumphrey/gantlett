Deadlines
==========================
**Status: built on the Mac and the Linux port.** The iPad has it by sharing the Mac's code.

A task, milestone, or summary can have a deadline: the day it must be finished by. The chart shows it, says when the plan misses it, and measures slack against it. It is a promise the plan is checked against, not a rule the plan obeys. **A deadline never moves anything, and never stops anything being moved**, because in Gantlett things sit where the person put them.

It differs from what's there already:
- A **baseline** is what was planned, recorded from the chart. A deadline is set by hand, usually by somebody else, and doesn't change when the plan is baselined again.
- A **time bar** is a line down the whole chart, for a date that matters to everything ("Trade show"). It checks nothing. A deadline belongs to one item.

What counts as missed
--------------------------
A deadline is a whole day, and finishing on that day meets it.
- **A task or summary** misses it when its last day worked is after the deadline: `endDay` is past the midnight that ends the deadline day.
- **A milestone** misses it when its own day, the one its inspector shows, is after the deadline.
- **By how much** is in calendar days, as a baseline's variance is, and judged with the same half-day tolerance.
- Progress makes no difference. A finished task that ended after its deadline still missed it.

A milestone linked finish to start sits on the day after its predecessor's last day, so work ending on a Thursday puts it on the Friday, and a Thursday deadline on that milestone is missed by a day. That agrees with the dates on the chart. A deadline for the work itself belongs on the task or its summary.

One function answers this for the canvas, inspector, pictures, and assistant alike (`ChartModel.deadlineStatus(for:)`: none, met with days to spare, or missed by days).

Slack and the critical path
--------------------------
Slack becomes how far an item could slip before the plan finishes later **or a deadline is missed**, whichever comes first. In the analysis (`CriticalPathAnalysis`), each task's and milestone's latest start is also held to:
- its own deadline;
- the deadline of every summary it's inside, at any depth, since a phase is only finished when all of it is. For this the limit is the midnight ending the deadline day, for milestones too, so nothing inside a summary is over while the summary itself is on time;
- its successors' latest starts, as now. So a deadline reaches back along the links to everything it depends on.

What follows:
- An item exactly on its deadline has no slack and is critical, even if the plan finishes weeks later. So are the items that drive it. The critical path therefore reads as "what can't slip", and can have more than one end.
- A task counted in working days has its slack to a deadline counted that way too, so one finishing on a Friday with a Sunday deadline has none and is critical, though its inspector says "2 days to spare".
- Past a deadline, slack is negative by the days it's over, in calendar days. The inspector reads "3 days over (critical)" rather than "None (critical)". Slack already negative from a broken link reads the same way.
- A chart with no deadlines gives exactly the figures it gives today.
- The plan's finish is still its last item's finish. A deadline later than that adds no slack.
- The outline, Colour By ▸ Critical Path, and the assistant's `slackDays` all follow, coming from the same analysis.
- An item in a dependency cycle has no slack, as now, but its deadline is still met or missed.

On the chart
--------------------------
A deadline is a small marker in its item's own row, at the end of the deadline day: a thin upright line the height of the row, with a small downward triangle at its top. On a milestone or summary it starts at the top of the shape rather than of the row, so it doesn't cross the label above.
- A deadline before the chart's first day draws at the page's left edge.
- **Met**, it's quiet: the theme's secondary text colour, the triangle hollow.
- **Missed**, it's the critical path's red, the triangle filled, and a thin dashed red line runs along the row from the marker to the item's end. The filled triangle and dashed line mean it doesn't rely on colour.
- It draws above bars, since a missed deadline usually falls within its own item's bar, with a hairline in the page's colour round it so it shows on any bar.
- It takes no clicks. A click there reaches whatever is beneath.
- With weekends hidden, a deadline on a Saturday or Sunday draws at the end of the Friday. Whether it's missed is still judged on the real dates.
- A label beside the bar starts after the marker when the two would overlap.
- **While an item is dragged or resized its marker stays put**, and turns red or quiet as the drag crosses it, from the same moved chart that draws the rest of the preview. This includes everything the drag carries along.
- **A collapsed summary** shows its own deadline, and also any missed ones hidden inside it, each at its own date, so closing a phase can't hide that it's late. Hidden deadlines that are met aren't shown.
- The timeline band and navigator don't show deadlines.

Deadlines are always drawn, with no switch: a chart has only those somebody set. They're part of the page, so Copy Chart, printing, export, and Quick Look carry them, and the picture's crop and the page's extent take in every marker drawn. Copying a selection carries its items' markers. Every renderer takes them from one shared geometry (`DeadlineMark`), as with baseline marks.

Setting one
--------------------------
The Schedule tab of a task, milestone, or summary has a **Deadline** group, directly above Baseline:
- A **Finish By** switch and date picker. Switched on, it starts at the item's own last day (a milestone's own day), so it starts met. Switched off, the deadline goes.
- Beneath, the result: "On the day", "4 days to spare", or, in red, "Missed by 2 days".

It works on a locked item, as Baseline does, since lock is about handling. With several objects selected it isn't shown, like the other dates.

The background inspector's Summary gains a line, only when the chart has a deadline: "Deadlines: 5, 2 missed", or "5, all met". Clicking the first selects the items that miss theirs. The assistant's `summary` carries `deadlines` and `missedDeadlines` on the same terms.

Each change is one undo step, "Set Deadline" or "Remove Deadline". The deadline is an absolute date, so extending the project's start leaves it alone, and so does moving the item or the whole plan. Copies and duplicated tabs keep it, unlike a baseline, since it's something the person set rather than a record of the original.

The assistant
--------------------------
- `addItem` and `updateItem` take `deadline`: a date (`2026-12-18`), or `none` to remove it. It's ignored, with a problem reported, on kinds that can't have one when it isn't a date, or when it's more than 36,500 days from the project's start.
- Its chart state gives an item's `deadline`, and `daysPastDeadline` when it's missed.
- The prompt, the same words on both platforms, says: a date an item must be done by is its `deadline`; a date that matters to the whole chart is a time bar; set or change one only when the person gives the date or asks; and never move a deadline to make a plan fit. Asked to make a plan meet its deadlines, it moves or shortens work.
- "Deadline" as an item kind still makes a time bar, as it does now.
- gantlett-mcp gets the same through `edit_chart` and its chart reading, and its tool descriptions say so.

Levelling ignores deadlines, and can push a task past one. The marker then turns red, and the levelling is one undo away.

In the file
--------------------------
An optional `deadline` on the item, as `"2026-12-18"`: a plain day with no time zone, as holidays are, naming the last acceptable day. It's written only when set, with no format version bump. A value that isn't a date reads as no deadline. Older builds that keep unknown keys preserve it.

Interchange
--------------------------
- **CSV** gains a `Deadline` column, written only when an item has one. On import it answers to "Deadline", "Finish By", "Must Finish By", and "Complete By". "Due" and "Due Date" still mean the finish, as they do now.
- **MSPDI** has a `Deadline` element on a task, written at 17:00 on the day and read as that day. The schema's order puts it after `ConstraintType` and before `Notes`. Like the rest of the writer this is unconfirmed against MS Project.
- **MS Project's constraints:** a "Finish No Later Than" constraint (`ConstraintType` 7) on a task with no `Deadline` is read as one, from its `ConstraintDate`. Others are ignored, as all are today. Export still writes "As Soon As Possible" and never a constraint.
- **GitLab:** an issue's due date is still the task's finish, and a milestone's still its diamond. A deadline is the chart's own: never fetched, compared, or pushed, and a refresh leaves it alone. So a deadline can hold the date promised while GitLab's due date moves.

Left for later
--------------------------
- **"No earlier than" dates.** They would have to act on drags, links, and levelling, where a deadline only watches.
- **Dragging the marker** to change the date. It sits on or beside the bar's own resize handle, where a slip would change a promise unnoticed.
- **A deadline for the whole plan.** A deadline on an outermost summary, or on the final milestone, does it.
- **A switch to hide them**, if a presentation turns out to want one.
- **App Intents:** setting one, and a "What will miss its deadline?" beside What's Slipping?, which stays about the baseline.
- **Levelling that avoids missing them.**

Tests
--------------------------
Both platforms, same fixtures:
- **Missed or met:** a task ending the day before, on, and after its deadline; the same for a milestone and a summary; across a clock change.
- **Slack:** a deadline before, at, and after the plan's finish; carried back over each of the four link types; from a summary to a nested child, and to a milestone on the midnight that ends the day; a working-day task over a weekend; no deadlines giving unchanged figures.
- **Drawing:** the marker's geometry with weekends shown and hidden; missed ones inside a collapsed summary; the crop taking in a marker beyond the last bar; the drag preview matching the result.
- **Editing:** one undo step each way; copies keeping it; the project's start being extended; a locked item.
- **Files:** a round trip through `.gantt`, CSV, and MSPDI; "Due Date" still the finish; constraint 7 read, others ignored; the key absent when unset.
- **Assistant:** set, changed, removed, and refused on a box; the chart state's fields.
- **GitLab:** a refresh and a push both leaving it alone.

Elsewhere in the specification
--------------------------
Deadlines are also mentioned in `canvas.md` (Schedule Overview's account of slack, and the Summary), `ui-style.md` (the marker and the inspector group), `presentation-output.md` (the crop, and label placement), and `interchange.md`. The help pages `critical-path-and-baseline`, `inspector`, and `import-export` describe them, the same on both platforms.
