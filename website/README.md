# Gantlett website

A static, single-page marketing site. No build step and no dependencies: open `index.html` in a browser, or serve the folder:

    python3 -m http.server -d website 8000

## Layout

- `index.html`: the page. Sections are Hero, Spectrum (cartoon to critical path), Features, Structure (swimlanes, deadlines, repeats, baselines), Resources and levelling, Themes, Assistant, In the box, Formats and MCP, Platforms, the downloads, and the footnotes. The footnotes carry the licence, the AI credit, and the disclaimer in the About box's words (`gantlett/AboutBox.swift`): change them together.
- `assets/css/site.css`: all styling. Colours are the brand's (`gantlett/Branding.swift`). It follows the system's dark mode, and a `data-theme="light|dark"` attribute on `<html>` overrides that.
- `assets/img/icon.svg`, `mark.svg`: the app icon and the bare mark, assembled from `gantlett/AppIcon.icon`'s layers. Change them when the icon changes.
- `assets/img/app-mac.png`: the screenshot at the top of the page. Replace it when the app's look changes.
- `assets/img/demo.gif`: a plan being drawn in the Mac app, at the top of the repository's README. The page doesn't use it.
- `assets/img/social.jpg`: the link preview picture (1280 × 640, the size GitHub asks for), **drawn** from `tools/social.html` by `swift website/tools/draw_social.swift`, on a Mac. GitHub keeps its own copy for links to the repository, so upload a new one there too, in Settings ▸ General ▸ Social preview.
- `assets/img/*.svg` (the rest): chart illustrations **generated** by `tools/draw_illustrations.py`. Don't edit them by hand.

## Illustrations

    python3 website/tools/draw_illustrations.py

This redraws the drawn window (`hero-app.svg`, which the screenshot has replaced on the page), the five theme thumbnails, the spectrum pair, the swimlanes, and the levelling before and after pair. It uses the app's own theme values, milestone and summary geometry, label-contrast rule, and utilisation counting, all copied from `gantlett/Themes.swift`, so keep it in step when those change.

## Publishing

`.github/workflows/website.yml` publishes this folder to GitHub Pages when it changes on `main`. Pages has to be turned on once, in the repository's Settings ▸ Pages, with GitHub Actions as its source.

The download links name a version, here and in the repository's README. Change them when a release is published, not before, or they lead nowhere.

## Still to do

- **More screenshots.** The Mac window is a real capture. Windows and Linux ones, and later an iPad one, would suit the Platforms section.
- **Further pages.** For example a feature tour, the MCP server's setup instructions, a privacy page (the assistant sends charts to Claude or Apple Intelligence), and release notes.
