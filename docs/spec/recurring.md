Recurring tasks
==========================
**Status: built on the Mac and the Linux port.** The iPad has it by sharing the Mac's code.

A task or milestone can repeat: a steering meeting every second Tuesday, a report on the last day of each month. It's one object with one name, drawn once for each time it happens, all on its own row. Changing it changes every occurrence.

**The object is the first occurrence, and the rest are worked out from it.** Nothing about them is stored but the rule, so they can't fall out of step with it. Summaries and decorations don't repeat.

The rule
--------------------------
- **Every** 1 to 99 **days, weeks, or months.** By the month it falls on the same date ("the 15th"), or on the same weekday of the month ("the second Tuesday"). A date the month doesn't have is its last day, and a fifth weekday is the last one.
- **Ending** on a date, which can itself hold an occurrence, or after a number of times, the first included.

Occurrences are counted from the first, so moving one off a holiday doesn't move those after it.
- One that falls on a weekend or a chart holiday is held on the next working day. When the first is itself on such a day, the others stay where they fall, since the person chose a day off.
- One that would start before the one before it has ended is left out. So a daily task skips the weekend rather than doubling up on the Monday.
- Each lasts as many calendar days as the first. A task with people or hours is counted as such a task always is, in the days they work, their own calendars and leave included.
- There are never more than 500.

What follows the whole series, and what follows the first
--------------------------
- **The whole series:** a summary's span, the page's extent and the picture's crop, the plan summary's dates, resources (each occurrence asks for its people, and levelling works round them), and whether a deadline is missed, which is judged on the last.
- **The first only:** links, lag, the critical path, and the baseline. Slack is how far the first can move, held to a deadline by the last. A regular meeting isn't what finishes a plan, so a series running past the last task doesn't move the plan's finish. A link into it says when the series can begin.
- **Progress** is of the series: at 50%, the first half of the occurrences are done.
- **Hours** are for each occurrence.
- **Levelling** doesn't move a repeating task, which is at a set time. It moves the other work round every occurrence.
- **Status** (Colour By, and the filter) is behind when an occurrence that's over isn't done.
- **Moving** the first past the end date leaves just the first. The end date is one the person chose, so it doesn't follow a drag. A template's does, with every other date in it.

On the chart
--------------------------
- Every occurrence is drawn as the item is, in its colour and at its height. Only the first has the name, the handles, the marker chips, and the resource badges, and only it meets links.
- Clicking or dragging any of them selects or moves the whole series, and a drag or resize shows them all where letting go would leave them.
- **The name** goes inside the first bar when it fits. When it doesn't, Automatic puts it before the first, where it reads as the row's heading, or after the last when there's no room before. Beside means after the last. A name's dates run from the first to the last.
- The timeline band shows a repeating task as one bar from its first to its last, and a repeating milestone as its first.
- They're part of the page, so Copy Chart, printing, export, PowerPoint, Quick Look, and the navigator all draw them.

Setting it
--------------------------
The Schedule tab of a task or milestone has a **Repeat** group, below its dates:
- **Repeats:** Never, Daily, Weekly, or Monthly. Turned on, it runs to the plan's last day, or for five times when that's too soon to repeat at all.
- **Every** so many; **On** the date or the weekday, for months; **Ends** on a date or after a number of times. Switching how it ends keeps the occurrences there are.
- Beneath, the result: "7 times, the last on 14 Dec 2026".
- **Separate Occurrences,** also in the item's context menu, makes each one an ordinary object of its own on the same row, for when one has to differ. The first keeps the item's links, baseline, and name on the chart. The others have the same name with their labels hidden. A name that was before the first is set to stay there, since Automatic would put it under the second.

Each is one undo step. The group is dimmed on a locked item.

The assistant and gantlett-mcp
--------------------------
- `addItem` and `updateItem` take `repeats`: the rule in words, or `none` to stop. The words are `every 2 weeks until 2027-03-26`, `every month by weekday for 6 times`, and so on, with `daily`, `weekly`, `fortnightly`, `monthly`, and `quarterly` also read. One that can't be read, or on a kind that can't repeat, is left out and reported.
- The chart state gives `repeats` in the same words, `occurrences`, and `lastOccurrence`.
- The prompt says that something regular is one item with `repeats`, never one for each time.
- The on-device Apple Intelligence model isn't offered it, to keep the choices it has few.

The file and interchange
--------------------------
- **The file:** an optional `repeats` on the item: `{"every": 2, "unit": "weeks", "until": "2027-03-26"}`, or with `"times": 6`, and `"byWeekday": true` only when it is. It's written only when set, with no format version bump. One that can't be read is no rule. An older build shows just the first.
- **CSV and Excel:** a `Repeats` column in the assistant's words, written only when something repeats, and also read under "Repeat", "Recurrence", and "Recurs". Update from a file settles it like any other field.
- **MSPDI:** each occurrence is a task of its own, "Steering meeting 1", "Steering meeting 2", so the people are asked for on the right days. The rule isn't written, so a file read back has separate tasks. MS Project's own recurring tasks are read as the summary and tasks they're stored as.
- **GitLab:** an issue's dates are the first occurrence's.

How it's built
--------------------------
`Recurrence` is in `gantlett/Recurrence.swift`, as `GanttItem.recurrence`. `ChartModel.occurrences(of:)` is the one function that works the days out, giving copies of the item where they fall, each with its share of the progress. `seriesEnd(of:)` is the last one's end, and `ChartMetrics.laterOccurrences(of:in:)` is where every renderer draws the rest.

The port has the same: `Recurrence` in `linux_qt/src/model/Recurrence.h`, `ChartModel::occurrences`, `seriesFinish`, and `Geometry::laterOccurrences`.

Left for later
--------------------------
- **Skipping, moving, or renaming one** while keeping the rest a series.
- **Several days a week** (Monday, Wednesday, and Friday). Two or three weekly tasks do it.
- **A baseline of every occurrence.**
- **Check Design** measuring labels against the later occurrences.
- **MSPDI's own form** of a recurring task, once it can be tried in MS Project.
- **App Intents.**

Tests
--------------------------
`gantlettTests/RecurrenceTests.swift`: when they fall (days off, holidays, both kinds of month, short months, overlaps, people's calendars and leave), what follows the series and what follows the first, progress, drawing and the label, what a new rule starts with, separating, the file, CSV and MSPDI, templates, and the assistant. The port pins the same cases in `tst_model` (`repeats…` and `separatingRepeats…`), with the inspector and the canvas in `tst_ui`, updating from a file in `tst_import`, and gantlett-mcp in `tst_mcp`.
