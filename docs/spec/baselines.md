Baselines
==========================
**Status: built on the Mac and the Linux port.** The iPad has it by sharing the Mac's code.

A baseline is the plan as it stood when it was recorded, kept so the chart can show how far things have moved. What one records, how it's drawn, and how slip is read from it are in `canvas.md` (Schedule Overview) and `ui-style.md`. This file is about keeping several.

**A chart can keep any number, and is compared with one at a time.** A plan is often committed to more than once: at kickoff, after a change of scope, at a replan. Each says something different about being late. Drawing them all at once would put several thin bars under every task, so the chart shows one, and changing which is a menu choice.

The one compared
--------------------------
Everything that says "the baseline" means the one compared: the marks, an item's planned dates and variance, the chart's slippage summary, What's Slipping?, CSV, and Update from a file. Choosing another changes them all together.

- **Set Baseline** (⌥⌘B) records the plan into the one compared, replacing what it held, as it always has. With none, it makes the first.
- **Set Baseline for Selection** does the same for just the selected items.
- **Add Baseline** records the plan as a further baseline, keeps the others, and compares with the new one.
- **Compare With** chooses another, and shows the baseline if it was hidden.
- **Clear Baseline** forgets the one compared. When others are left, the one set most recently is compared next. Clearing it for some items only takes those items out of it, until none are left.

Each is one undo step. Setting, adding, and comparing all turn the marks on, so the person sees what they did.

An item has dates only in the baselines it was there for. In the others it has none, and reads as unplanned. A copy of an item is in none.

Names
--------------------------
A chart's first baseline is just "the baseline". When a second is added they become "Baseline 1" and "Baseline 2", and either can be renamed, as "Kickoff" or "Board approval". The only one can be named too. A blank name is refused, and one that's taken has a number added, since the assistant finds a baseline by its name. They're listed in the order they were added.

Where it's done
--------------------------
- **Edit menu:** Set Baseline, Set Baseline for Selection, Add Baseline, Compare With ▸ (the baselines, the one compared ticked; dimmed with fewer than two), Clear Baseline.
- **The Chart tab's Baseline group:** Show; Compare With, once there are two; the name of the one compared; when it was set and how the plan stands against it; and Update, Add, and Clear. With no baseline there is only Set Baseline.
- **An item's Schedule tab** says which it's compared with, once there are two.

The file
--------------------------
The one compared is stored where the only one always was: `baselineStart` and `baselineFinish` on each item, and `baselineSetAt` on the chart. An app that knows of one baseline therefore shows the right one, and can set or clear it.

The chart's optional `baselines` lists them all, in order, once there's more than one or the only one has a name: `id`, `name`, and, for each one not compared, `setAt` and `items`, a list of `id`, `start`, and `finish` (exclusive, like the item's own). The one compared is the entry without `items`. A chart with a single unnamed baseline is saved exactly as before.

A file changed by an app that knows of one is put right as it's read:
- The baseline cleared: the entry without `items` goes, and the latest of the others is compared.
- A baseline on the items with no entry for it: it gets one, "Baseline", at the head of the list.

Interchange
--------------------------
- **MSPDI:** the one compared is MS Project's baseline 0, and the others are its 1 to 10, in order. Any past ten are left out. Read back, 0 is "Baseline" and the others "Baseline 1" to "Baseline 10", since the format has no place for names or for when each was set. Interim plans are skipped.
- **CSV and Excel:** just the one compared, in its two columns.
- **Update from a file** (`external-ids.md`) settles the dates of the one compared and leaves the others alone. Importing over the chart replaces them all.
- **Templates** are saved with none.

The assistant and gantlett-mcp
--------------------------
The chart state lists `baselines` (name, day set, and which is compared) when the file would. The items' baseline fields are for the one compared.
- `setBaseline` with a `name` the chart doesn't have adds a baseline; with one it has, updates that one and compares with it; with none, updates the one compared. `items` limits it.
- `compareBaseline` takes a `name`.
- `clearBaseline` with a `name` forgets that one. `items` works only for the one compared.

It holds the chart to 50. App Intents' Set Baseline and What's Slipping? work on the one compared.

How it's built
--------------------------
`ChartBaseline` and the model's `addBaseline`, `compareBaseline`, `renameBaseline`, and `removeBaseline` are in `gantlett/Baseline.swift`, run through `ChartCommand`. Choosing another swaps its dates with those on the items, so nothing that reads the baseline had to change. `ChartModel.allBaselines` is the list to show, `repairBaselines()` runs after a file is read. On the port, `ChartBaseline` is in `linux_qt/src/model/ChartModel.h` and the rest are functions in `namespace Baseline` (`model/Baseline.h`): `add`, `compare`, `rename`, `remove`, `all`, and `repair`.

Left for later
--------------------------
- Drawing two at once, or comparing two baselines with each other.
- App Intents naming one.
- Taking an item out of a baseline that isn't compared.

Tests
--------------------------
`gantlettTests/BaselineTests.swift`: adding, comparing there and back, updating only the one compared, work added later, clearing, names, each command as one step, the file (as before with one, saved with several, and both repairs), later builds' keys, templates, MSPDI and CSV, and the assistant. The port has the same cases in `tst_model` (`baselines…`), with the menu and inspector in `tst_ui`.
