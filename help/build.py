#!/usr/bin/env python3
"""Builds Gantlett's help for every platform from one source.

    python3 help/build.py

Reads the pages listed in CONTENTS from help/pages/, expands the markers
below, and writes:

  gantlett/Gantlett.help   an Apple Help Book for the Mac (indexed for search
                           with hiutil when it's available)
  linux_qt/help/           the port's pages and contents, which its CMake compiles in
  linux_qt/help-mac/       the same for the port on a Mac, with a Mac's keys and menus

Markers, usable anywhere in a page:
  {{key:cmd+shift+L}}      a shortcut: ⇧⌘L on the Mac, Ctrl+Shift+L on the port
  {{menu:File>Export}}     a menu path: File ▸ Export
  {{mac}}…{{/mac}}         text only the Mac's help keeps
  {{linux}}…{{/linux}}     text only the port's help keeps, on a Mac too
  {{other}}…{{/other}}     text only the port's help on Linux and Windows keeps
  {{oldmac}}…{{/oldmac}}   text only the port's help on a Mac keeps
  {{cmd}}                  the command key's name: ⌘ (Command) or Ctrl
  <a href="page.html">     links between pages, by slug

Standard library only, so it runs anywhere Python 3 does.
"""

import html
import json
import re
import shutil
import subprocess
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
PAGES = ROOT / "help" / "pages"
STYLE = ROOT / "help" / "help.css"

# (section, [(slug, title), …]) in reading order.
CONTENTS = [
    ("Getting started", [
        ("welcome", "Welcome to Gantlett"),
        ("window", "The Gantlett window"),
        ("first-plan", "Build your first plan"),
    ]),
    ("Working with charts", [
        ("adding-objects", "Add tasks, milestones, and other objects"),
        ("arranging", "Select, move, resize, and arrange"),
        ("text-and-labels", "Names, text, and labels"),
        ("linking", "Link tasks, and close or open gaps"),
        ("scheduling", "Durations, working days, and progress"),
        ("resources", "People, teams, and their time"),
        ("levelling", "Resource graph and levelling"),
        ("critical-path-and-baseline", "Critical path, slack, and baselines"),
        ("markers", "Markers: risk, difficulty, and flags"),
        ("themes", "Themes, colours, and styles"),
        ("time-scale-and-views", "Zoom, time scale, and views"),
        ("tabs", "Several charts in one document"),
        ("templates", "Start from a template"),
        ("presenting", "Titles, slides, printing, and pictures"),
        ("import-export", "Import and export schedules"),
        ("assistant", "The assistant"),
        ("design-check", "Check the design"),
    ]),
    ("Reference", [
        ("menus", "Menus"),
        ("shortcuts", "Keyboard shortcuts and gestures"),
        ("inspector", "The inspector"),
        ("toolbar", "The toolbar"),
    ]),
]

BOOK_TITLE = "Gantlett Help"
BOOK_ID = "org.flatnet.gantlett.help"

MAC_KEYS = {"cmd": "⌘", "shift": "⇧", "alt": "⌥", "opt": "⌥", "ctrl": "⌃"}
MAC_ORDER = ["ctrl", "alt", "opt", "shift", "cmd"]
LINUX_KEYS = {"cmd": "Ctrl", "shift": "Shift", "alt": "Alt", "opt": "Alt", "ctrl": "Meta"}
LINUX_ORDER = ["cmd", "ctrl", "alt", "opt", "shift"]
NAMED = {
    "mac": {"return": "↩", "delete": "⌫", "escape": "Esc", "esc": "Esc", "left": "←", "right": "→",
            "up": "↑", "down": "↓", "tab": "⇥", "space": "Space", "plus": "+", "minus": "−"},
    "linux": {"return": "Enter", "delete": "Delete", "escape": "Esc", "esc": "Esc", "left": "←", "right": "→",
              "up": "↑", "down": "↓", "tab": "Tab", "space": "Space", "plus": "+", "minus": "−"},
}


# What each platform's help keeps of the text marked for some of them.
KEEPS = {"mac": {"mac"}, "linux": {"linux", "other"}, "oldmac": {"linux", "oldmac"}}


def shortcut(spec, platform):
    platform = "linux" if platform == "linux" else "mac"
    parts = [p.strip().lower() for p in spec.split("+") if p.strip()]
    key = spec.split("+")[-1].strip()
    mods = [p for p in parts[:-1]]
    named = NAMED[platform].get(key.lower())
    shown_key = named if named else key.upper() if len(key) == 1 else key
    if platform == "mac":
        ordered = [m for m in MAC_ORDER if m in mods]
        return "".join(MAC_KEYS[m] for m in ordered) + shown_key
    ordered = [m for m in LINUX_ORDER if m in mods]
    return "+".join([LINUX_KEYS[m] for m in ordered] + [shown_key])


def expand(text, platform):
    # The two that can be inside {{linux}} come first.
    for mark in ("other", "oldmac", "linux", "mac"):
        if mark in KEEPS[platform]:
            text = re.sub(r"\{\{/?%s\}\}" % mark, "", text)
        else:
            text = re.sub(r"\{\{%s\}\}.*?\{\{/%s\}\}" % (mark, mark), "", text, flags=re.S)
    text = re.sub(r"\{\{key:([^}]+)\}\}",
                  lambda m: "<kbd>%s</kbd>" % html.escape(shortcut(m.group(1), platform)), text)
    text = re.sub(r"\{\{menu:([^}]+)\}\}",
                  lambda m: '<span class="menu">%s</span>' % " ▸ ".join(
                      html.escape(p.strip()) for p in m.group(1).split(">")), text)
    text = text.replace("{{cmd}}", "Ctrl" if platform == "linux" else "⌘ (Command)")
    leftover = re.findall(r"\{\{[^}]*\}\}", text)
    if leftover:
        sys.exit("unexpanded markers: %s" % leftover)
    return text


def flat_pages():
    return [(section, slug, title) for section, pages in CONTENTS for slug, title in pages]


def description(body):
    match = re.search(r"<p>(.*?)</p>", body, re.S)
    text = re.sub(r"<[^>]+>", "", match.group(1)) if match else ""
    return html.escape(" ".join(html.unescape(text).split())[:200], quote=True)


def page_html(slug, title, body, platform, prev_page, next_page):
    head = [
        '<meta charset="utf-8">',
        '<meta name="viewport" content="width=device-width, initial-scale=1">',
        "<title>%s</title>" % html.escape(title),
        '<link rel="stylesheet" href="help.css">',
    ]
    if platform == "mac":
        if slug == "index":
            head.append('<meta name="AppleTitle" content="%s">' % BOOK_TITLE)
        head.append('<meta name="description" content="%s">' % description(body))
    nav = []
    if slug != "index":
        nav.append('<a href="index.html">Contents</a>')
    if prev_page:
        nav.append('<a href="%s.html">‹ %s</a>' % (prev_page[1], html.escape(prev_page[2])))
    if next_page:
        nav.append('<a href="%s.html">%s ›</a>' % (next_page[1], html.escape(next_page[2])))
    footer = '<p class="pager">%s</p>' % " · ".join(nav) if nav else ""
    return ("<!DOCTYPE html>\n<html lang=\"en\">\n<head>\n%s\n</head>\n<body>\n%s\n%s\n</body>\n</html>\n"
            % ("\n".join(head), body.strip(), footer))


def contents_body():
    parts = ["<h1>%s</h1>" % BOOK_TITLE,
             "<p>Gantlett draws plans as Gantt charts you can shape by hand, from a few bars on a slide to a "
             "linked, resourced schedule. Start with <a href=\"first-plan.html\">Build your first plan</a>, "
             "or pick a topic.</p>"]
    for section, pages in CONTENTS:
        parts.append("<h2>%s</h2>" % html.escape(section))
        parts.append("<ul class=\"contents\">")
        parts.extend('<li><a href="%s.html">%s</a></li>' % (slug, html.escape(title)) for slug, title in pages)
        parts.append("</ul>")
    return "\n".join(parts)


def render(platform):
    pages = flat_pages()
    out = {"index": page_html("index", BOOK_TITLE, expand(contents_body(), platform), platform, None,
                              pages[0] if pages else None)}
    for i, (section, slug, title) in enumerate(pages):
        source = PAGES / (slug + ".html")
        if not source.exists():
            sys.exit("missing page: %s" % source)
        body = expand(source.read_text(encoding="utf-8"), platform)
        for link in re.findall(r'href="([^"#:]+)\.html', body):
            if link != "index" and link not in {p[1] for p in pages}:
                sys.exit("%s links to a page that doesn't exist: %s" % (slug, link))
        out[slug] = page_html(slug, title, body, platform,
                              pages[i - 1] if i > 0 else None, pages[i + 1] if i + 1 < len(pages) else None)
    return out


def write_mac(pages):
    book = ROOT / "gantlett" / "Gantlett.help"
    lproj = book / "Contents" / "Resources" / "en.lproj"
    index = lproj / "Gantlett.cshelpindex"
    previous = index.read_bytes() if index.exists() else None
    if book.exists():
        shutil.rmtree(book)
    lproj.mkdir(parents=True)
    (book / "Contents" / "Info.plist").write_text(MAC_INFO_PLIST, encoding="utf-8")
    for slug, text in pages.items():
        (lproj / (slug + ".html")).write_text(text, encoding="utf-8")
    shutil.copy(STYLE, lproj / "help.css")
    hiutil = shutil.which("hiutil")
    if hiutil:
        subprocess.run([hiutil, "-I", "corespotlight", "-Caf", str(index), str(lproj)],
                       check=True, capture_output=True)
    else:
        # Only a Mac can index the book. Elsewhere the last index is kept, not lost.
        if previous is not None:
            index.write_bytes(previous)
        print("hiutil not found: the Help Book's search index wasn't rebuilt; run this on a Mac if its pages changed")


def write_port(pages, name):
    folder = ROOT / "linux_qt" / name
    if folder.exists():
        shutil.rmtree(folder)
    folder.mkdir(parents=True)
    for slug, text in pages.items():
        (folder / (slug + ".html")).write_text(text, encoding="utf-8")
    shutil.copy(STYLE, folder / "help.css")
    contents = [{"section": section, "pages": [{"slug": s, "title": t} for s, t in entries]}
                for section, entries in CONTENTS]
    (folder / "contents.json").write_text(json.dumps(contents, indent=1, ensure_ascii=False) + "\n", encoding="utf-8")


MAC_INFO_PLIST = """<?xml version="1.0" encoding="UTF-8"?>
<!DOCTYPE plist PUBLIC "-//Apple//DTD PLIST 1.0//EN" "http://www.apple.com/DTDs/PropertyList-1.0.dtd">
<plist version="1.0">
<dict>
\t<key>CFBundleDevelopmentRegion</key>
\t<string>en</string>
\t<key>CFBundleIdentifier</key>
\t<string>%s</string>
\t<key>CFBundleInfoDictionaryVersion</key>
\t<string>6.0</string>
\t<key>CFBundleName</key>
\t<string>%s</string>
\t<key>CFBundlePackageType</key>
\t<string>BNDL</string>
\t<key>CFBundleShortVersionString</key>
\t<string>1</string>
\t<key>CFBundleSignature</key>
\t<string>hbwr</string>
\t<key>CFBundleVersion</key>
\t<string>1</string>
\t<key>HPDBookAccessPath</key>
\t<string>index.html</string>
\t<key>HPDBookIndexPath</key>
\t<string>Gantlett.cshelpindex</string>
\t<key>HPDBookTitle</key>
\t<string>%s</string>
\t<key>HPDBookType</key>
\t<string>3</string>
</dict>
</plist>
""" % (BOOK_ID, BOOK_TITLE, BOOK_TITLE)


if __name__ == "__main__":
    write_mac(render("mac"))
    write_port(render("linux"), "help")
    write_port(render("oldmac"), "help-mac")
    print("help written for %d pages" % (len(flat_pages()) + 1))
