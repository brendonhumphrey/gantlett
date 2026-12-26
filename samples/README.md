# Sample projects

## Autonomous Vehicle Retrofit.gantt

A fictional year-long programme (4 May 2026 to 25 March 2027) to retrofit supervised self-driving to a hybrid SUV prototype. It's a demonstration file, not a real plan, and it exercises most of what Gantlett does:

- **Master Schedule tab**: 298 entries.
  - 11 phases containing 38 workstreams (nested summary tasks).
  - 172 tasks and 26 milestones.
  - 219 relationships of all four types (finish-to-start, start-to-start, finish-to-finish, start-to-finish).
  - Annotations: title and team text boxes, separators, time bars, callouts, labels, and arrows.
- **Seven staff with their own calendars.** Aiko works a Mon–Thu week and Sam a Mon–Sat roster.
  - Tasks are scheduled around everyone's availability, so the utilisation graph at the bottom is flat.
  - The one exception is a deliberate crunch before the Preliminary Design Review (PDR), which double-books Priya and Aiko so that **Level Resources** has something to fix.
- **Effort-driven tasks.** HARA, CAN reverse engineering, and model retraining have their duration derived from hours of work.
- **Views switched on.** Critical path (the track trials, road pilots, demo, and close), timeline band, and utilisation graph.
- **Executive Summary tab**: the same programme redrawn as a one-page, presentation-style Gantt.

The file is generated. To change it, edit the plan in `generate_retrofit_sample.py` and run:

```
python3 samples/generate_retrofit_sample.py
```

The generator computes summary spans, summary rows, effort-driven durations, and relationship floors exactly as the app does, and asserts that every relationship holds. So nothing moves when the chart is first edited. Weekdays are computed in the Australia/Sydney time zone, as the app computes them in its local zone. Set `GANTLETT_TZ` to regenerate for another zone.

## excel

Small workbooks for the import tests, on every platform. `make.py` writes them from Python's standard library alone:

- `plan.xlsx`: a plan with a title above its headings, a hidden sheet, grouped rows, merged cells, formulas, and a total.
- `plan-changed.xlsx`: the same plan later, for updating from.
- `plan-1904.xlsx`: one that counts its dates from 1904.
- `formula-without-an-answer.xlsx`: one that's refused.

`plan-libreoffice.xlsx` is `plan.xlsx` saved by LibreOffice, so `make.py` doesn't write it. None was saved by Excel.
