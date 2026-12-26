Swimlanes
==========================
**Status: built on both platforms, on the Mac first and then the port.**

A swimlane is a named band of rows across the whole chart, with a heading at its left: "Marketing", "Engineering", "Suppliers". It says whose work, or which strand of work, a row belongs to.

**A lane is a place on the page, not an owner of tasks.** An object is in the lane whose rows it sits on, and moving it to another lane is dragging it there. Being in a lane changes nothing about its dates, links, or resources.

It differs from what's there already:
- A **summary task** is a phase. It owns its children, its dates come from theirs, and it collapses. A phase can sit in one lane or run across several.
- A **box** is a drawing. It has no name on the page, covers only the days it's drawn over, and doesn't grow when a row is added inside it.

Rows
--------------------------
A lane has a first row and a number of rows, at least one. Lanes never overlap. Rows in no lane are allowed, above, between, and below them, for a title note or the project's own milestones.

**Work stays in its lane.** Whatever opens or closes rows on the chart (dropping into a summary, grouping, indenting, a GitLab refresh, Remove Empty Rows) makes the lane it happens in taller or shorter, and moves the lanes beneath with their contents.
- A summary sits on the row above its first child. When that child is on its lane's first row, the lane gains a row at its top rather than the bar rising into the lane above. (The port does this when a group is made; its bars aren't moved afterwards.)
- The row just beneath a phase is a place to drop something at its end, but not when that row is another lane's.
- Sort Rows by Start Date sorts within each lane.
- Remove Empty Rows leaves a lane with nothing in it one row.
- Rows folded under a collapsed summary fold in a lane as anywhere else. A lane whose rows are all folded isn't drawn, nor one whose work a filter hides (see `find-and-filter.md`).

Adding one
--------------------------
Insert ▸ Swimlane, or double-clicking its tile in the palette. Where it goes depends on what's selected:
- **With objects selected,** it goes round the rows they're on, from the first to the last. Selecting a phase and adding a lane puts a lane round the phase.
- **With part of an existing lane selected,** that lane is split: the new one starts at the first selected row and takes the rest of it. When the selection starts on the lane's first row, the new one takes just the selected rows and the old one keeps the rest. It never reaches past the lane it starts in.
- **With a lane selected,** or everything in one, it's a new, empty lane of three rows directly beneath that one.
- **With nothing selected,** it's a new, empty lane of three rows, beneath everything on the chart.

It's selected as it arrives, so typing names it. New ones are "Swimlane", "Swimlane-1", and so on.

Anything else inserted while a lane, or something in one, is selected goes in that lane, on the first free row after the selection, or one opened at its foot.

**Insert ▸ Swimlanes from Phases** makes one for each outermost summary, named after it and holding everything in it, in the order they stand. A phase's rows are brought together first if others are mixed among them. It's available when the chart has such a summary and no lanes yet.

Changing them
--------------------------
Clicking a heading selects the lane.
- **Rename:** type, or double-click the heading.
- **Height:** drag the bottom edge of its heading, by whole rows. If another lane is directly beneath, everything below moves too, so neither lane loses anything, and it stops at the last row in use. Otherwise only the edge moves, taking in rows that were in no lane or letting them go.
- **Order:** drag the heading up or down, or Move Up and Move Down in its context menu. The lane goes with everything on its rows.
- **Delete:** the Delete key, or the context menu. Only the lane goes. What was in it stays exactly where it is.
- **Inspector:** Name, Colour, Rows, Move Up and Move Down, and Delete.

Each is one undo step.

On the chart
--------------------------
- **Heading:** a column at the page's left edge, one block for each lane, filled with the lane's colour and holding its name, wrapped over as many lines as fit and ending in "…" when it's still too long. The column is as wide as the names need, from 72 to 160 points, and is there only when the chart has a lane.
- **Band:** the lane's rows are tinted faintly with its colour across the page, beneath the grid's lines, with a line along its top and bottom edges.
- **Colour:** each new lane takes the theme's palette slot the others use least, so lanes follow a theme change and keep their colours when reordered. One can be chosen instead, and Reset to Theme goes back.
- With the label column showing, the headings come first and the names after them.
- Lanes are part of the page: Copy Chart, printing, export, Quick Look, and the navigator all show them. The picture takes in the whole height of every lane, empty rows included. Copying a selection carries none.
- A drag shows the chart as letting go would leave it.

The assistant
--------------------------
- `addSwimlane` (`name`, and optionally `row`, `rows`, and `color`), `updateSwimlane` (`name`, `rows`, `color`, and `position` to reorder), and `deleteSwimlane`.
- `addItem` and `updateItem` take `lane`, a lane's name or id. The item goes on the first free row in it, or a new one at its foot when there's none. A `row` that's already in that lane is kept. A summary takes its children along.
- A lane is named rather than given a handle, ignoring case, so one added earlier in a batch can be used by the operations after it. When two share a name, the chart state gives their ids.
- `addSwimlane` with a `row` goes round those rows, moving nothing, and is refused when they overlap another lane or its name is taken. With no `row` it's an empty one beneath everything. Deleting one isn't a destructive change, since what was in it stays. An item naming a lane there isn't is still added, with a problem reported.
- Its chart state lists `swimlanes`, each with its rows, and each item's `lane`.
- The prompt says: use lanes when the person asks for them, or for work by team or workstream; a phase is still a summary.
- gantlett-mcp gets the same through `edit_chart` and its chart reading.
- The on-device Apple Intelligence model isn't offered them, to keep the choices it has few.

In the file
--------------------------
An optional `swimlanes` list on the chart, each with `id`, `name`, `row`, `rows`, and its colour as an object's is saved. It's written only when there are any, with no format version bump. Lanes that overlap, or have less than one row, are put right on opening. An older build that keeps unknown keys preserves them but doesn't move them as rows change.

Left for later
--------------------------
- **Sub-lanes,** a second level of heading inside a lane.
- **Swimlanes from Resources,** or from a marker. A phase shared by two people would have to be split between lanes.
- **Collapsing a lane** to its heading.
- **CSV:** a Swimlane column, out and in. An import replaces the chart, lanes included.
- **Colour By ▸ Swimlane.**
- **Setting the heading's width by hand,** or turning its text on its side.
- **Templates:** Product Launch is the natural one to gain lanes, now both platforms draw them.
- **Dragging the palette's tile** onto the chart. It's double-clicked, or Insert ▸ Swimlane.

Tests
--------------------------
Both platforms, same cases (`gantlettTests/SwimlaneTests.swift` has the Mac's; the port's are the `swimlane…` cases in `linux_qt/tests/tst_model.cpp` and `tst_ui.cpp`):
- **Rows:** grouping, dropping in, outdenting, and moving a collapsed phase each growing or shrinking the right lane, with everything else still in its own; a lane never losing its last row; sorting within lanes; removing empty rows.
- **Adding:** round a selection, splitting a lane from its middle and from its first row, beneath a selected one, and from phases, their rows together or mixed.
- **Changing:** height with a lane beneath and without, order with loose rows between, delete, and a drag being the same command as the menu's.
- **Drawing:** the headings' width with and without the label column, wrapping, a folded lane, the picture's crop, a selection's picture without any, and colours through a theme change.
- **Files:** a round trip, no key when there are none, overlaps put right, and unknown keys kept.
- **Assistant:** adding, filling, changing, and deleting; a phase moved whole; what's refused; the chart state.

Elsewhere in the specification
--------------------------
Swimlanes are also mentioned in `ui-style.md` (the heading, its handle, and the menu) and `presentation-output.md` (the crop, and the label column). The help pages `arranging`, `menus`, and `inspector` describe them.
