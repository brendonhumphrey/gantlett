PowerPoint Slides
==========================
**Status: built on both platforms, and in both gantlett-mcps.** Each has been tried in LibreOffice Impress, and the Mac's file checked against the published Office schemas, but neither has been opened in PowerPoint.

File ▸ Export ▸ PowerPoint Slide (.pptx)… saves the chart as a slide made of PowerPoint's own shapes. Every bar, label, milestone, and link can be selected, moved, recoloured, and retyped there, by somebody who doesn't have Gantlett.

**It is the same picture, made of different parts.** What's on the slide, where, and in what colour is what Copy Chart, Print, and the other exports draw (see `presentation-output.md`), from the same crop and the same shared layouts. It is one way: a slide edited in PowerPoint doesn't come back.

It differs from what's there already:
- **SVG, PDF, and PNG** are one picture. It can be scaled, but nothing in it can be changed. (PowerPoint can break up an SVG, but what comes out is loose outlines and text, with no bars or links.)
- **Microsoft Project XML** carries the schedule and none of the drawing. A slide carries the drawing and none of the schedule: moving a bar there changes no dates.

The slide
--------------------------
- One slide, holding the tab in front, as every export does. With objects selected, the save panel asks All or Selection, as for a picture.
- **Size:** the chart's slide frame decides it: 13.33 × 7.5 inches for Widescreen, 10 × 7.5 for Standard. With no frame it's Widescreen, since a slide has to have a shape.
- **Fit:** the picture is scaled, up or down, to fit the slide and centred on it, text and line widths with it. A framed chart therefore fills the slide exactly.
- The page's colour is the slide's background, so it can be changed as any slide's is.
- The title block's title is the slide's own title, so it names the slide in PowerPoint's outline and for screen readers. With no title block the slide has none.

What becomes what
--------------------------
Everything drawn is a native shape. Nothing falls back to a picture.

| On the chart | On the slide |
|---|---|
| Task | A rectangle with the theme's corners, holding its own label as its text when that sits inside |
| Milestone | A diamond or triangle |
| Summary | A freeform with the theme's outline |
| Label beside, before, or above its shape | A text box |
| Link | A connector, attached to both shapes |
| Text, text box, callout, box, separator, time bar | The matching shape or text, turned as it's turned on the chart. A text box's or callout's words wrap where PowerPoint wraps them |
| Arrow | A line with PowerPoint's own arrowhead, grouped with its name |
| Resource badges, marker chips | Circles and small shapes with their text |
| Progress | A strip or paler part over the bar. Where a bar is part paled its label is a text box on top, in both its colours, since anything over a bar covers its words |
| Baselines, deadlines | Shapes of their own, which stay put when a bar is moved |
| Swimlanes, title block, timeline, label column, legend | Shapes and text boxes |
| Dates, grid, weekends, today's line | Text boxes and lines |
| Utilisation graph | Shapes, one for each resource's bars; not a PowerPoint chart |

**Parts stay together.** A bar with badges, chips, or progress on it is one group, so dragging it takes them along. A plain bar is just a shape. A label outside its shape is in the group too.

**Links are real connectors,** drawn with the bends the chart draws and attached to the shapes at each end, so PowerPoint runs them again when a bar is moved. The way it runs them then is its own. A link drawn with rounded corners has square ones, and its arrowhead is the nearest of PowerPoint's three sizes, whose smallest is about four points: on a chart shrunk a long way the heads are larger than the chart's. A link to something inside a collapsed summary meets the bar at the hidden item's date, and moves to the bar's end once PowerPoint runs it again.

**The background keeps out of the way.** The grid and shading, the dates, and each band but the title block are a group each, with few shapes in them: all the grid's lines of one weight are one shape. They're locked, so a slip of the mouse doesn't drag the grid away. PowerPoint's Selection pane unlocks them. Whatever of them is off the slide is left out, rather than hanging over its edge.

**Everything has a name.** Each shape is called what its item is called, so the Selection pane reads as the plan does. An item's shape also has a description for screen readers: "Task, 21 Sep to 4 Oct, 60% complete".

**Order** in front and behind is the chart's.

Colours and fonts
--------------------------
- The chart's palette becomes the slide's theme colours: its first six slots are Accents 1 to 6, its eighth is the second text colour, and the page and the text on it are the background and text colours. Text on the page is one near-black throughout, where the chart's bands differ by a shade or two.
- An object in one of those colours is linked to it rather than having the colour written in, so changing the deck's colours, or pasting into another deck with its theme, recolours the chart. Pasting with Keep Source Formatting keeps the chart's own. Anything else, such as a custom colour, the seventh slot, the critical path's red, a white label on a bar, and the grid's greys, is written in and stays.
- A font chosen in the chart, for its theme or for one object, is named on the text. Text in the system font uses the deck's own font, which is Arial in the exported file, since Apple's isn't on a Windows computer.
- A label's box doesn't wrap or shrink, so a font of slightly different width moves its end but never loses words. A label the chart cuts short with "…" is cut short on the slide too; the shape's name has it in full.

Where else
--------------------------
- **gantlett-mcp:** `export_chart` takes `pptx`, with an `output_path`, since the file isn't text.
- **The assistant** doesn't export, as with every other format.
- **Help:** `presenting` and `menus`.

Left for later
--------------------------
- **Every tab in one deck,** a slide each. They'd have to share one slide size.
- **Pasting native shapes** from Copy or Copy Chart, rather than a picture.
- **Updating a slide** made earlier from a chart that has changed, keeping what was done to it.
- **The utilisation graph as a PowerPoint chart,** with its figures behind it.
- **Starting from a company's `.potx` template.**
- **Keynote's own format.** Keynote opens a `.pptx`.
- **Trying it in PowerPoint:** above all that it opens without offering to repair the file, how a link runs once a bar is moved, and what the locks stop.
- **A picture's crop reaching a separator's or time bar's whole length:** one on the chart makes the slide as wide as the page, and the plan on it small. It's so for every export, but a slide shows it most.

Tests
--------------------------
Both platforms, same cases (the Mac's in `gantlettTests/PowerPointTests.swift`, the port's the `slide…` tests in `linux_qt/tests/tst_model.cpp`):
- **The file:** the parts PowerPoint needs, each well-formed and each relationship pointing at something; unique shape ids; the slide's size for each frame.
- **Agreement:** each item's shape where the picture draws it, scaled; every label's words present; a folded item absent; a selection's slide holding only it.
- **Shapes:** the kind of each; a bar's label inside it and beside it; a group for a bar with badges and none without; a turned text; escaping in names.
- **Links:** each attached to the right side of the right shapes for all four types, and its bends where the route has them.
- **Colours and fonts:** a palette colour linked and a custom one written; opacity; a chosen font named and the system's not.

Building it
--------------------------
`PPTXChartRenderer` mirrors `SVGChartRenderer` in order and takes its positions from the same layouts, so a change to what one draws is made in the other. `PPTXDrawing` writes the shapes and colours, and `PPTXPackage` the file round them, zip included, with no library.

The port has the same three, `PptxChartRenderer`, `PptxDrawing`, and `PptxPackage`, in `src/render/`. Its one `ChartRenderer` paints every other picture, so there the slide shares that renderer's layouts: what each draws is worked out once (`ChartRenderer::pageGrid` and `linkLook`, `MarkerRender::chipLook` and `legendLayout`, `ResourceGraph::strip`, and the like), then painted by one and written as shapes by the other.

Each platform's slide is a picture of its own chart, so where the two charts are drawn differently so are the slides: the port's bars are one flat colour where the Mac's are a gradient, and its header is taller. The choice of arrowhead is the same on both. The words of a bar partly done are a text box on top in either theme on the port, since the strip that darkens what's done is as tall as the bar.

Elsewhere in the specification
--------------------------
The menu item is in `ui-style.md` and `presentation-output.md`, and the MCP format in `mcp-server.md`.
