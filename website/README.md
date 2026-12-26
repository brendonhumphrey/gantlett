# Gantlett website

A static, single-page marketing site. No build step and no dependencies: open `index.html` in a browser, or serve the folder:

    python3 -m http.server -d website 8000

## Layout

- `index.html`: the page. Sections are Hero, Spectrum (cartoon to critical path), Features, Structure (swimlanes, deadlines, repeats, baselines), Resources and levelling, Themes, Assistant, In the box, Formats and MCP, Platforms, the call to action, and the footnotes. The footnotes carry the licence, the AI credit, and the disclaimer in the About box's words (`gantlett/AboutBox.swift`): change them together.
- `assets/css/site.css`: all styling. Colours are the brand's (`gantlett/Branding.swift`). It follows the system's dark mode, and a `data-theme="light|dark"` attribute on `<html>` overrides that.
- `assets/img/icon.svg`, `mark.svg`: the app icon and the bare mark, assembled from `gantlett/AppIcon.icon`'s layers. Change them when the icon changes.
- `assets/img/*.svg` (the rest): chart illustrations **generated** by `tools/draw_illustrations.py`. Don't edit them by hand.

## Illustrations

    python3 website/tools/draw_illustrations.py

This redraws the hero window, the five theme thumbnails, the spectrum pair, the swimlanes, and the levelling before and after pair. It uses the app's own theme values, milestone and summary geometry, label-contrast rule, and utilisation counting, all copied from `gantlett/Themes.swift`, so keep it in step when those change.

## Still to do

- **Download or sign-up destination.** The "Get Gantlett" buttons point at the closing section, whose button reads "Coming soon" (there's a `TODO` in `index.html`).
- **Real screenshots.** The illustrations are drawn to match the app. Real captures of the Mac, iPad, and Linux windows would add credibility, especially in the Platforms section.
- **Further pages.** For example a feature tour, the MCP server's setup instructions, a privacy page (the assistant sends charts to Claude or Apple Intelligence), and release notes.
- **Social preview image.** An `og:image` PNG for link previews.
- **Hosting.** Nothing here assumes a host. Any static host (GitHub Pages, Netlify, Cloudflare Pages) can serve the folder as it is.
