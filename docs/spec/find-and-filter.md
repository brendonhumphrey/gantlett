Find and Filter
==========================
**Status: built on the Mac and in the Linux port.** The iPad has it by sharing the Mac's code.

Two ways round a chart too big to take in at once:
- **Find** goes to an item by name. It changes where you're looking.
- **A filter** shows only the items that match: Ana's work, what's marked Risk, what's behind. It changes what the chart shows, until it's turned off.

They differ from what's there already:
- **Collapsing** and outline levels show less by where things sit in the outline. A filter goes by what they are.
- **Colour By** picks out a resource, a marker, or a status by colour, leaving everything in view.
- **Spotlight** finds an item in any saved chart, from outside the app.

What matches text
--------------------------
Both look in the name of anything that shows one: tasks, milestones, summaries, time bars, and notes (text, callouts, text boxes, arrows). Boxes and separators have none. Case and accents don't matter, spaces at either end are ignored, and what's typed is looked for as a whole, anywhere in the name.

Find
--------------------------
Edit ▸ Find ▸ Find… (⌘F) opens a strip above the canvas: a field, how many match ("2 of 5", or "Not found"), Previous and Next, and Done. ⌘F with the strip open goes back to its field. It's the window's, not the chart's, so it's never saved, printed, or undone.
- **Matches are in reading order:** down the rows, and along each by date. Next after the last goes round to the first.
- **Typing goes to the first match** at or after the selected item. It's selected and scrolled into view. Typing changes nothing in the chart.
- **Return, or Find Next (⌘G), goes on to the next;** Find Previous (⇧⌘G) goes back. From the canvas they go on from whatever is selected, and they work with the strip closed.
- **One that can't be seen** is still counted. While typing, one inside a collapsed summary selects that summary, and one a filter is hiding is left where it is, the strip saying "hidden by the filter". Return then goes to it, opening the summaries round it or bringing it into the filtered view. That's one undo step, "Show Item", since both are saved with the chart.
- **Esc or Done** closes the strip, leaving the last match selected and the canvas ready for the keyboard. The text is kept for next time, selected.
- It looks on the tab in front.

A filter
--------------------------
View ▸ Show Filter (⇧⌘F), or the toolbar's Filter button, opens a strip above the canvas with the choices in it:
- **Name:** text, as above. It takes effect a moment after typing stops, or on Return.
- **Resource:** tasks allocated to any of those ticked.
- **Marker:** items carrying any of those ticked, at any level.
- **Status:** Complete, On Track, Behind, or Not Started, any of those ticked, in the words and by the rules Colour By ▸ Status uses. It judges tasks and milestones. A summary's progress is only its contents', so one counts just when it holds nothing.

An item has to satisfy every choice that's been made. The strip says how many do ("6 match", or "Nothing matches"). A narrow window has the three menus as one, **Show Only**.

The strip stays open from tab to tab, each tab showing its own choices.

**The strip is there whenever a filter is on**, so nobody takes a filtered chart for the whole plan. Done, Hide Filter, or the toolbar button turns the filter off and closes it. There is no way to put the strip away and leave the filter on.

What a filtered chart shows
--------------------------
**It hides what doesn't match, rather than dimming it.** Dimming would leave the plan as long as before, which is what a filter is for getting away from, and Colour By already dims in its way.
- **A match brings its context:** every summary it's in, however deep, and any note glued to it or them. A note that matches brings the item it's glued to.
- **A summary that matches** shows by itself. What it holds shows only if it matches too.
- **Collapsing gives way.** A match inside a collapsed summary shows, since hiding it would defeat the filter. Collapse, Expand, and Outline Level aren't offered meanwhile, and the arrows go. Each summary is as it was once the filter is off.
- **Links** show when both ends do. One to something hidden goes, rather than pointing at nothing.
- **Time bars** always show: they're the whole chart's dates.
- **Notes glued to nothing** show only when they match, which takes a filter by name alone. Separators don't show.
- **Boxes** show when something in view stands on one of their rows, and shrink to the rows left.
- **Rows close up.** Only rows with something in view on them take any height, as when a summary is collapsed (see `ui-style.md`). Nothing's row changes, so turning the filter off puts everything back exactly.
- **Swimlanes** keep the rows still showing. One whose work is all hidden isn't drawn; one with nothing in it to hide stays.
- **Deadlines and baselines** are drawn for what's in view.
- **The figures are still the whole plan's:** a summary's dates and progress, slack and the critical path, the resource graph, the legend, the timeline band, the inspector's Summary, and levelling.

Pictures of it
--------------------------
**Every picture of the chart is as it's seen**, as with collapsing: Copy Chart, printing, picture and PowerPoint export, the navigator, Quick Look, and gantlett-mcp's pictures. Filtering to one person and exporting gives that person's plan. CSV and Microsoft Project files carry the whole plan, since they move the plan rather than a view of it.

Editing while filtered
--------------------------
Everything in view can be edited as usual, but for one thing: **objects keep their rows.** Dragging and the arrow keys move them in time only. The rows on either side of one aren't its neighbours, and dropping a phase among them could land its hidden work on top of other hidden work. An object goes into or out of a summary from the inspector, the context menu, or Tab.

**What you're working on doesn't vanish.** Something in view that an edit stops matching (a task finished while the filter shows Behind) stays in view, and so does anything added, by hand, by pasting, or by the assistant. They're kept until the choices change or the filter is turned off. So is anything the app is asked to go to: a click on the timeline band, a list about GitLab, Spotlight, or Find.

Only things in view can be selected, so Select All takes those. Commands for the whole chart (Sort Rows by Start Date, Level Resources, Remove Empty Rows, Set Baseline) still act on all of it. Distribute Vertically isn't offered. Check Design looks at the whole chart.

A status goes by today's date, so a chart left open past midnight is filtered afresh when it next changes.

Whose it is
--------------------------
**A filter belongs to its chart and is saved with it**, as collapsing, Hide Weekends, and the overlays are. So a tab for each person can be one plan duplicated and filtered, Quick Look shows what the window does, and each tab has its own. Turning one on, changing it, and turning it off are undo steps, "Filter" and "Turn Off Filter".

It names resources and markers by id. Deleting one takes it out of the filter, and a filter with nothing left to ask goes. Importing a plan over the chart, and saving a template, leave it behind.

In the file
--------------------------
An optional `filter` on the chart, written only when there is one, with no format version bump:
```json
"filter": {"text": "paint", "resources": [ids], "markers": [ids], "statuses": ["behind"], "also": [ids]}
```
Each key is written only when it holds something. `statuses` are `complete`, `onTrack`, `behind`, and `notStarted`; one a build doesn't know is ignored. `also` is what's kept in view though it doesn't match. A build without filters shows everything, and keeps the key if it keeps unknown ones.

How it's built
--------------------------
`ChartFilter` (`gantlett/Filter.swift`, the port's `model/Filter`) says what matches and `Folding` turns that into what's hidden and which rows fold, so every renderer follows from the one place that hides anything. `ChartCommand.setFilter` and `ChartCommand.reveal` are the ways in. `ChartModel.keepInView(since:)` runs wherever an edit settles, and in a drag's preview. `ChartFind` puts the matches in order and steps through them.

Left for later
--------------------------
- **Finding across tabs,** as Keynote finds across slides, and in notes, swimlanes, and resources.
- **Find and replace.**
- **More to filter by:** nobody allocated, a marker's level, a range of dates, a swimlane, critical, or missing a deadline; and showing one phase with everything in it.
- **Pausing a filter** without losing its choices, and naming one to use again.
- **Moving between rows while filtered.**
- **The assistant:** filtering when asked, and being told that a filter is on. It sees and edits the whole plan.
- **App Intents:** opening a chart filtered.

Tests
--------------------------
`gantlettTests/FindAndFilterTests.swift`, and the same cases in the port's `tst_model`, whose `tst_ui` also drives the two strips and `tst_mcp` a filtered chart:
- **Matching:** case and accents; each choice alone and together; a summary's status; notes, boxes, and separators.
- **Showing:** the summaries and notes a match brings; inside a collapsed summary; links; time bars and boxes; rows closing up; swimlanes; deadlines.
- **Editing:** rows kept in a drag and its preview, and the dates it gives the same as unfiltered; what stops matching, and what's added, staying in view; the choices changing.
- **Pictures:** an exported picture leaving out what's hidden, and CSV not.
- **Files:** a round trip, no key without one, an unknown status, a deleted resource, a template.
- **Find:** order, going round, from the selection, and revealing what's hidden either way.

Elsewhere in the specification
--------------------------
`ui-style.md` has the two strips and the toolbar button, `presentation-output.md` what pictures show, and `templates.md` what a template leaves out. The help's "Zoom, time scale, and views" page describes both.
