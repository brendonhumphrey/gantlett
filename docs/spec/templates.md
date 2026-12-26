Templates
==========================
**Status: built on the Mac and the Linux port.** The iPad has the code but no way to reach it (see Left for later).

A template is a plan to start from: a whole document, every tab of it, kept so that a new chart can begin as a copy. Some come with the app, and any chart can be saved as one. **A chart made from a template is an ordinary new chart.** It has no link back, so changing the template later doesn't reach it, and changing it doesn't touch the template.

It differs from what's there already:
- A **saved theme** is a look, applied to a chart that exists. A template is the plan itself, and carries its look with it.
- **Duplicate** copies a file as it stands, dates, progress, and all. A template starts again: at a new date, with nothing done.

Starting a chart from one
--------------------------
File ▸ New from Template… (⇧⌘N) opens the template chooser, modelled on Keynote's theme chooser. File ▸ New (⌘N) still opens an empty chart at once, so the quickest start stays one keystroke.
- The chooser is a window of its own, since it's wanted most when no chart is open. On Linux, where the app closes with its last window, a chart chosen from an untouched new one takes its place, as Open does there. It shows a grid of thumbnails with names, the built-in ones first under "Gantlett", then the person's own under "My Templates", in name order.
- A thumbnail is the template's front tab, drawn as Finder's icon for it would be (`ChartPreview.thumbnailDocument`).
- Beneath is **Starts in the week of**, a date picker that opens on this week.
- Choose, Return, or a double-click opens the chart as a new, untitled, unsaved document and closes the chooser. Cancel or Escape closes it.
- A template that can't be read is left out rather than stopping the others showing. The folder is read again whenever the window comes to the front.

Dates
--------------------------
A template's dates are only its shape. A new chart moves **every date in it by the same whole number of weeks**, so that the first day of the page (of the earliest page, with several tabs) falls in the week chosen.
- Whole weeks, so Mondays stay Mondays and work doesn't slide onto a weekend. The tabs keep their places relative to each other.
- What moves: each chart's start and end, deadlines, and a title block's fixed date.
- **Holidays don't move**: they're real days, whatever plan is laid over them. Work counted in working days is settled round them as after any edit, so it can run longer than it did in the template.
- A template saved in another time zone is read as the days it was saved on, as any chart is (`persistence.md`, Days in another time zone). The built-in ones are written against UTC, and start on a Monday everywhere.
- The move is on the calendar, not in lots of 24 hours, so a clock change between the two dates doesn't shift anything by a day.

Saving one
--------------------------
File ▸ Save as Template… asks for a name and saves the whole document, all its tabs. The document itself isn't changed, so there's nothing to undo.

It keeps the plan and leaves out the record of carrying it out:
- **Left out:** progress (every task back to 0%), the baseline, each resource's leave, and what objects and resources stand for elsewhere (the GitLab connections and references). None is true of the next project, and a second chart holding the same issues would push different dates to them.
- **Kept:** everything else, including tasks, links, notes, resources and who does what, markers, deadlines, holidays, themes, page settings, bands, locks, and what's collapsed.
- A filter that's on is turned off (see `find-and-filter.md`), so the new chart starts by showing everything.

The question says so: "Progress, the baseline, leave, and links to GitLab are left out."

The name offered is that of the person's own template the chart began as, or was last saved as, in this window, and otherwise the file's.

A name already in use asks first, then replaces that template. That's how one is edited: start a chart from it, change it, and save it under the name offered. A built-in's name can't be taken. A name can't be empty, and one is compared ignoring case.

Managing them
--------------------------
One of the person's own has a context menu in the chooser: Rename…, Delete…, and, on the Mac, Show in Finder. Deleting asks first, saying that charts made from it aren't affected, and can't be undone. A built-in has none.

In the file
--------------------------
A template is an ordinary `.gantt` file, with no format of its own. Its name is the file's name.
- **Where they live:** a Templates folder beside the saved themes' (`~/Library/Application Support/Gantlett/Templates` on the Mac, the desktop's own data folder on Linux), or `GANTLETT_TEMPLATES_DIR` when set. The Mac's App Store build has its own, inside its container, as with themes.
- So any chart put in that folder is a template, and one is shared by sending the file: whoever gets it opens it and chooses Save as Template…, or drops it in the folder.
- What saving leaves out is also left out when a chart is made, since a file dropped in the folder never went through saving.
- Characters a file name can't hold (`/`, `:`, and a leading dot) are replaced with `-`.
- **The built-in ones** are `.gantt` files too, one set in `gantlett/Templates` that both apps are built with, so they're the same on each. They can be opened and changed in Gantlett itself.

The built-in templates
--------------------------
Each is small enough to read at a glance, about ten to twenty objects, and uses what Gantlett draws well. Names are generic, and nobody is allocated.
- **Simple Project:** four phases (Plan, Design, Build, Deliver) with linked tasks and a closing milestone.
- **Product Launch:** product, marketing, and sales work side by side, meeting at a launch date.
- **Software Release:** sprints, testing, a feature freeze, and a release.
- **Event:** worked back from the day itself, with deadlines for the bookings.
- **Roadmap:** a year by quarter for a slide, with boxes for the themes of work and no links.

The assistant
--------------------------
It neither makes a chart from a template nor saves one: both act on the machine or on another document rather than the chart in front. Asked for a kind of plan, it writes one, as now. gantlett-mcp's `create_chart` is unchanged.

Left for later
--------------------------
- **A template as a new tab** in a document that's already open.
- **Choosing a default,** so that File ▸ New uses it.
- **Placeholders,** as in "[Client] launch", filled in as the chart is made.
- **Working back from an end date,** for an event whose day is fixed.
- **App Intents:** "New chart from my launch template".
- **The iPad:** its launch screen could offer them beside New Chart. It has no menu bar to save one from.

Tests
--------------------------
Both platforms, same fixtures:
- **Dates:** moved by whole weeks into the week chosen, earlier and later, from a page starting midweek; across a clock change; two tabs keeping their distance; deadlines and the fixed title date moving; holidays staying, with working-day tasks settled round them.
- **Leaving out:** progress, baseline, leave, and connections gone, from saving and from a file put in the folder by hand; everything else kept, unknown keys included; the document saved from unchanged.
- **The library:** save, replace, rename, and delete; a built-in's name, an empty one, and one in use refused; names with characters a file can't hold; an unreadable file skipped.
- **Built-ins:** every one opens on a Monday, has no item outside its page, no broken link or missed deadline, and has nothing for Check Design to report.
- **A new chart:** untitled and unsaved, and the template's file untouched after it's edited and saved.

Elsewhere in the specification
--------------------------
Templates are also mentioned in `ui-style.md` (the File menu and the chooser) and `ipad.md`. The help page `templates` describes them, with pointers from `first-plan`, `menus`, and `shortcuts`.
