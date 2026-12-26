#!/usr/bin/env python3
"""Draws the website's chart illustrations as SVG.

Every picture of a chart on the site comes from here rather than from a
drawing tool, so they share one set of rules and can be redrawn when the
app's look changes. The rules follow the app's own:

- Theme values (kind colours, palettes, page, grid, header, link and today
  colours, corner styles, milestone and summary shapes) are copied from
  `gantlett/Themes.swift`. Change a theme there, change it here.
- Milestone and summary outlines follow `ThemeGeometry` in the same file.
- Label contrast is the app's: white, or near-black when the fill's
  luminance is over 0.6.
- The utilisation band counts demand per resource per working day and
  hatches only the over-allocated resource's own band, as the app does.
- Swimlanes, deadlines, and repeats follow `docs/spec/swimlanes.md`,
  `deadlines.md`, and `recurring.md`.

Run it from anywhere; it writes into ../assets/img:

    python3 website/tools/draw_illustrations.py
"""

import datetime as dt
import os
from xml.sax.saxutils import escape

OUT = os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "assets", "img")
FONT = "-apple-system, BlinkMacSystemFont, 'SF Pro Text', 'Helvetica Neue', Helvetica, Arial, sans-serif"
ACCENT = "#0A84FF"
CRITICAL = "#E0533D"


# ---------------------------------------------------------------- colour --

def rgb(h):
    h = h.lstrip("#")
    return tuple(int(h[i:i + 2], 16) / 255 for i in (0, 2, 4))


def hexc(r, g, b):
    return "#%02X%02X%02X" % tuple(max(0, min(255, round(c * 255))) for c in (r, g, b))


def mix(a, b, t):
    ra, rb = rgb(a), rgb(b)
    return hexc(*(x + (y - x) * t for x, y in zip(ra, rb)))


def darker(h, f=0.72):
    return hexc(*(c * f for c in rgb(h)))


def luminance(h):
    r, g, b = rgb(h)
    return 0.299 * r + 0.587 * g + 0.114 * b


def label_on(fill):
    return "#1E1E1E" if luminance(fill) > 0.6 else "#FFFFFF"


def text_width(s, fs, weight=400):
    # A fair average for SF at small sizes; used only to decide whether a
    # label fits inside its bar.
    return len(s) * fs * (0.56 if weight < 600 else 0.6)


# ---------------------------------------------------------------- themes --
# From gantlett/Themes.swift. `grid` and `strength` give the line colour
# and how strongly it's drawn; Classic's unset page colours are the Mac's.

THEMES = {
    "classic": dict(
        name="Classic", page="#FFFFFF", grid="#8A93A3", strength=1.0,
        header_bg="#F6F7F9", header_text="#6B7280", secondary="#5B6270",
        task="#4A90D9", milestone="#E0533D", summary="#3A3F4B", callout="#FFF3B8",
        link="#6B7280", link_w=1.25, link_round=True, corners="rounded", bar_h=0.6,
        progress="darken", ms="triangle", summary_style="bracket", today="#E0533D",
        palette=["#4A90D9", "#50B86C", "#F5A623", "#E0533D", "#8E6AC8", "#2BB0A8", "#E86FA3", "#3A3F4B"],
        font_scale=1.0,
    ),
    "presentation": dict(
        name="Presentation", page="#FFFFFF", grid="#94A3B8", strength=0.55,
        header_bg="#F1F5F9", header_text="#475569", secondary="#64748B",
        task="#2F6FDE", milestone="#E5484D", summary="#334155", callout="#FEF3C7",
        link="#64748B", link_w=1.75, link_round=True, corners="pill", bar_h=0.68,
        progress="lighten", ms="diamond", summary_style="thin", today="#E5484D",
        palette=["#2F6FDE", "#2EAD6B", "#F29D38", "#E5484D", "#8B5CF6", "#14B8A6", "#EC4899", "#334155"],
        font_scale=1.12,
    ),
    "blueprint": dict(
        name="Blueprint", page="#0F2A4A", grid="#DCEBFF", strength=0.9,
        header_bg="#0B2240", header_text="#C9DCF5", secondary="#9CC3F0",
        task="#4FC3F7", milestone="#FFD54F", summary="#E3F2FD", callout="#E3F2FD",
        link="#9CC3F0", link_w=1.25, link_round=False, corners="square", bar_h=0.56,
        progress="darken", ms="diamond", summary_style="thin", today="#FF6B6B",
        palette=["#4FC3F7", "#81C784", "#FFD54F", "#FF8A65", "#BA68C8", "#4DD0E1", "#F48FB1", "#E3F2FD"],
        font_scale=1.0,
    ),
    "monochrome": dict(
        name="Monochrome", page="#FFFFFF", grid="#8A8A8A", strength=0.8,
        header_bg="#F2F2F2", header_text="#444444", secondary="#666666",
        task="#5A5A5A", milestone="#1F6FEB", summary="#222222", callout="#F2F2F2",
        link="#777777", link_w=1.25, link_round=False, corners="square", bar_h=0.6,
        progress="lighten", ms="triangle", summary_style="bracket", today="#1F6FEB",
        palette=["#5A5A5A", "#7A7A7A", "#9A9A9A", "#BDBDBD", "#3A3A3A", "#D6D6D6", "#1F6FEB", "#222222"],
        font_scale=1.0,
    ),
    "colorblind": dict(
        name="Colour-blind safe", page="#FFFFFF", grid="#8A93A3", strength=1.0,
        header_bg="#F6F7F9", header_text="#6B7280", secondary="#5B6270",
        task="#0072B2", milestone="#D55E00", summary="#333333", callout="#FFF3B8",
        link="#6B7280", link_w=1.25, link_round=True, corners="rounded", bar_h=0.6,
        progress="darken", ms="diamond", summary_style="bracket", today="#D55E00",
        palette=["#0072B2", "#E69F00", "#009E73", "#D55E00", "#CC79A7", "#56B4E9", "#F0E442", "#000000"],
        font_scale=1.0,
    ),
}

MARKERS = {
    "risk": dict(name="Risk", color="#E0533D", glyph="bang", levels=["Low", "Medium", "High"],
                 description="How likely the work is to slip"),
    "test": dict(name="Needs testing", color="#0E9F9A", glyph="check", levels=None,
                 description="Extra test pass required"),
    "vendor": dict(name="External dependency", color="#8E6AC8", glyph="link", levels=None,
                   description="Waits on a supplier"),
}


# ------------------------------------------------------------- geometry --

def milestone_points(style, cx, cy, size):
    x0, y0, x1, y1 = cx - size / 2, cy - size / 2, cx + size / 2, cy + size / 2
    if style == "triangle":
        return [(cx, y1), (x0, y0), (x1, y0)]
    return [(cx, y0), (x1, cy), (cx, y1), (x0, cy)]


def summary_points(style, x, y, w, h):
    if style == "bracket":
        cap_h, cap_w = min(h * 0.6, 10), min(w * 0.3, 10)
        bottom = y + h - cap_h
        return [(x, y), (x + w, y), (x + w, bottom), (x + w - cap_w, y + h), (x + w - cap_w, bottom),
                (x + cap_w, bottom), (x + cap_w, y + h), (x, bottom)]
    thick = max(2, h * 0.3)
    tick = min(max(2, thick * 0.8), w / 4)
    top = y + h / 2 - thick / 2
    return [(x, top), (x + w, top), (x + w, y + h), (x + w - tick, y + h), (x + w - tick, top + thick),
            (x + tick, top + thick), (x + tick, y + h), (x, y + h)]


def poly(points):
    return " ".join("%.1f,%.1f" % p for p in points)


def rounded_path(points, radius):
    """The app's rounded polyline: straight runs, a quadratic at each corner."""
    d = "M%.1f,%.1f" % points[0]
    for i in range(1, len(points) - 1):
        (px, py), (cx, cy), (nx, ny) = points[i - 1], points[i], points[i + 1]
        lin = ((cx - px) ** 2 + (cy - py) ** 2) ** 0.5
        lout = ((nx - cx) ** 2 + (ny - cy) ** 2) ** 0.5
        r = min(radius, lin / 2, lout / 2)
        if r <= 0.5 or lin == 0 or lout == 0:
            d += " L%.1f,%.1f" % (cx, cy)
            continue
        sx, sy = cx - (cx - px) / lin * r, cy - (cy - py) / lin * r
        ex, ey = cx + (nx - cx) / lout * r, cy + (ny - cy) / lout * r
        d += " L%.1f,%.1f Q%.1f,%.1f %.1f,%.1f" % (sx, sy, cx, cy, ex, ey)
    d += " L%.1f,%.1f" % points[-1]
    return d


def corner_radius(theme, h):
    return {"square": 0, "rounded": min(4, h / 4), "pill": h / 2}[theme["corners"]]


def glyph(kind, cx, cy, s, color):
    """A marker's glyph, drawn in `color`, centred in a tile of side s."""
    if kind == "bang":
        return ('<rect x="%.1f" y="%.1f" width="%.1f" height="%.1f" rx="%.1f" fill="%s"/>'
                '<circle cx="%.1f" cy="%.1f" r="%.1f" fill="%s"/>'
                % (cx - s * 0.07, cy - s * 0.3, s * 0.14, s * 0.38, s * 0.07, color, cx, cy + s * 0.24, s * 0.08, color))
    if kind == "check":
        return ('<path d="M%.1f,%.1f L%.1f,%.1f L%.1f,%.1f" fill="none" stroke="%s" stroke-width="%.1f" '
                'stroke-linecap="round" stroke-linejoin="round"/>'
                % (cx - s * 0.25, cy, cx - s * 0.06, cy + s * 0.2, cx + s * 0.27, cy - s * 0.22, color, s * 0.14))
    # link
    return ('<g fill="none" stroke="%s" stroke-width="%.1f"><rect x="%.1f" y="%.1f" width="%.1f" height="%.1f" rx="%.1f"/>'
            '<rect x="%.1f" y="%.1f" width="%.1f" height="%.1f" rx="%.1f"/></g>'
            % (color, s * 0.11, cx - s * 0.32, cy - s * 0.12, s * 0.36, s * 0.24, s * 0.12,
               cx - s * 0.04, cy - s * 0.12, s * 0.36, s * 0.24, s * 0.12))


def sparkle(cx, cy, r, color="#F5B400"):
    k = r * 0.28
    return ('<path d="M%.1f,%.1f Q%.1f,%.1f %.1f,%.1f Q%.1f,%.1f %.1f,%.1f Q%.1f,%.1f %.1f,%.1f Q%.1f,%.1f %.1f,%.1f Z" fill="%s"/>'
            % (cx, cy - r, cx + k, cy - k, cx + r, cy, cx + k, cy + k, cx, cy + r,
               cx - k, cy + k, cx - r, cy, cx - k, cy - k, cx, cy - r, color))


# ----------------------------------------------------------------- page --

class Page:
    """One chart page, drawn in its own coordinates from (0, 0)."""

    def __init__(self, theme, plan, *, days, day_w, row_h, start=dt.date(2026, 9, 7), today=None,
                 util=False, legend=False, fs=11, header=True, labels=True, selected=None,
                 animate=False, uid="p", pad_rows=0.3, color_by_phase=False):
        self.t = THEMES[theme] if isinstance(theme, str) else theme
        self.plan, self.days, self.day_w, self.row_h = plan, days, day_w, row_h
        self.start, self.today, self.util, self.legend = start, today, util, legend
        self.fs = fs * self.t["font_scale"]
        self.header, self.labels, self.selected, self.animate, self.uid = header, labels, selected, animate, uid
        self.color_by_phase = color_by_phase
        self.header_h = (40 if day_w >= 14 else 22) if header else 0
        self.rows_top = self.header_h + 6
        rows = max(i["r"] for i in plan["items"]) + 1
        self.rows_bottom = self.rows_top + rows * row_h + row_h * pad_rows
        self.util_h = 112 if util else 0
        self.legend_h = 30 if legend else 0
        self.lane_w = 84 if plan.get("lanes") else 0
        self.width = self.lane_w + (days + 1) * day_w + day_w / 2
        self.height = self.rows_bottom + self.util_h + self.legend_h + 6
        self.out = []

    # Positions -----------------------------------------------------------
    def X(self, day):
        return self.lane_w + self.day_w + day * self.day_w

    def row_cy(self, r):
        return self.rows_top + r * self.row_h + self.row_h / 2

    def weekend(self, d):
        return (self.start + dt.timedelta(days=d)).weekday() >= 5

    def fill_of(self, item):
        if item.get("color"):
            return item["color"]
        if item["k"] == "callout":
            return self.t["callout"]
        if self.color_by_phase and item.get("phase") is not None:
            return self.t["palette"][item["phase"]]
        return self.t[item["k"]] if item["k"] in ("task", "milestone", "summary") else self.t["task"]

    def line_color(self, strength):
        return mix(self.t["page"], self.t["grid"], strength * self.t["strength"])

    # Drawing -------------------------------------------------------------
    def draw(self):
        t, o = self.t, self.out
        o.append('<rect width="%.1f" height="%.1f" fill="%s"/>' % (self.width, self.height, t["page"]))
        grid_bottom = self.rows_bottom + self.util_h
        # Weekend shading, then lanes, then day and week lines.
        for d in range(-1, self.days + 1):
            x = self.X(d)
            if self.weekend(d) and self.day_w >= 6:
                o.append('<rect x="%.1f" y="%.1f" width="%.1f" height="%.1f" fill="%s"/>'
                         % (x, self.header_h, self.day_w, grid_bottom - self.header_h, self.line_color(0.07)))
        self.draw_lane_bands()
        for d in range(-1, self.days + 2):
            x = self.X(d)
            week = (self.start + dt.timedelta(days=d)).weekday() == 0
            if self.day_w < 10 and not week:
                continue
            o.append('<line x1="%.1f" y1="%.1f" x2="%.1f" y2="%.1f" stroke="%s" stroke-width="1"/>'
                     % (x, self.header_h, x, grid_bottom, self.line_color(0.38 if week else 0.13)))
        if self.header:
            self.draw_header()
        if self.today is not None:
            x = self.X(self.today)
            o.append('<line x1="%.1f" y1="%.1f" x2="%.1f" y2="%.1f" stroke="%s" stroke-width="1.3" stroke-dasharray="1.5 3" stroke-linecap="round"/>'
                     % (x, self.header_h, x, grid_bottom, t["today"]))
        self.geo = {i: self.geometry(it) for i, it in enumerate(self.plan["items"])}
        o.append('<g class="links">')
        for link in self.plan.get("links", []):
            self.draw_link(*link)
        o.append('</g>')
        for i, it in enumerate(self.plan["items"]):
            self.draw_item(i, it)
        self.draw_lane_headings()
        if self.selected is not None:
            self.draw_selection(self.selected)
        if self.util:
            self.draw_util()
        if self.legend:
            self.draw_legend()
        return ('<clipPath id="%s-page"><rect width="%.1f" height="%.1f"/></clipPath><g clip-path="url(#%s-page)">%s</g>'
                % (self.uid, self.width, self.height, self.uid, "\n".join(o)))

    def lanes(self):
        for name, slot, first, rows in self.plan.get("lanes", []):
            yield name, self.t["palette"][slot], self.rows_top + first * self.row_h, rows * self.row_h

    def draw_lane_bands(self):
        # A faint tint across the page, beneath the grid's lines.
        for _, color, y, h in self.lanes():
            self.out.append('<rect x="0" y="%.1f" width="%.1f" height="%.1f" fill="%s" fill-opacity=".09"/>' % (y, self.width, h, color))
            for edge in (y, y + h):
                self.out.append('<line x1="0" y1="%.1f" x2="%.1f" y2="%.1f" stroke="%s" stroke-opacity=".55"/>' % (edge, self.width, edge, color))

    def draw_lane_headings(self):
        for name, color, y, h in self.lanes():
            self.out.append('<rect x="0" y="%.1f" width="%.1f" height="%.1f" fill="%s"/>' % (y, self.lane_w, h, color))
            self.out.append(self.text(self.lane_w / 2, y + h / 2 + self.fs * 0.35, name, label_on(color), weight=650, anchor="middle"))

    def draw_deadline(self, it, g):
        # A line at the end of the deadline day with a triangle on top:
        # hollow when it's met; red, filled, and dashed to the item's end
        # when it's missed.
        x = self.X(it["deadline"] + 1)
        top, bottom = g["cy"] - self.row_h / 2 + 1, g["cy"] + self.row_h / 2 - 1
        missed = g["right"] > x + 0.5
        color = CRITICAL if missed else self.t["secondary"]
        self.out.append('<line x1="%.1f" y1="%.1f" x2="%.1f" y2="%.1f" stroke="%s" stroke-width="1.5"/>' % (x, top, x, bottom, color))
        self.out.append('<polygon points="%s" fill="%s" stroke="%s" stroke-width="1.2" stroke-linejoin="round"/>'
                        % (poly([(x - 4, top), (x + 4, top), (x, top + 6)]), color if missed else self.t["page"], color))
        if missed:
            self.out.append('<line x1="%.1f" y1="%.1f" x2="%.1f" y2="%.1f" stroke="%s" stroke-width="1.3" stroke-dasharray="4 3"/>'
                            % (x, bottom - 1, g["right"], bottom - 1, color))

    def draw_header(self):
        t, o = self.t, self.out
        o.append('<rect width="%.1f" height="%.1f" fill="%s"/>' % (self.width, self.header_h, t["header_bg"]))
        o.append('<line x1="0" y1="%.1f" x2="%.1f" y2="%.1f" stroke="%s"/>'
                 % (self.header_h, self.width, self.header_h, self.line_color(0.4)))
        two_rows = self.header_h >= 40
        fs = max(8, self.fs - 1)
        for d in range(0, self.days + 1):
            date = self.start + dt.timedelta(days=d)
            x = self.X(d)
            if date.weekday() == 0:
                o.append('<text x="%.1f" y="%.1f" font-size="%.1f" font-weight="600" fill="%s">%s</text>'
                         % (x + 4, 14 if two_rows else 15, fs, t["header_text"], date.strftime("%-d %b")))
                if two_rows:
                    o.append('<line x1="%.1f" y1="0" x2="%.1f" y2="%.1f" stroke="%s"/>'
                             % (x, x, self.header_h, self.line_color(0.38)))
            if two_rows:
                o.append('<text x="%.1f" y="34" font-size="%.1f" text-anchor="middle" fill="%s" fill-opacity=".75">%s</text>'
                         % (x + self.day_w / 2, fs - 1, t["header_text"], "MTWTFSS"[date.weekday()]))
        if two_rows:
            o.append('<line x1="0" y1="20" x2="%.1f" y2="20" stroke="%s"/>' % (self.width, self.line_color(0.2)))

    def geometry(self, it):
        cy = self.row_cy(it["r"])
        h = self.row_h * self.t["bar_h"] * it.get("size", 1)
        k = it["k"]
        if k == "task":
            x, w = self.X(it["s"]), it["d"] * self.day_w
            return dict(x=x, y=cy - h / 2, w=w, h=h, cy=cy, left=x, right=x + w)
        if k == "milestone":
            x = self.X(it["s"])
            s = h * 0.92
            return dict(x=x - s / 2, y=cy - s / 2, w=s, h=s, cy=cy, left=x - s / 2, right=x + s / 2, cx=x)
        if k == "summary":
            x, w = self.X(it["s"]), it["d"] * self.day_w
            sh = h * 0.62
            y = cy - sh / 2 + (self.row_h * 0.16 if self.labels else 0)
            return dict(x=x, y=y, w=w, h=sh, cy=y + sh / 2, left=x, right=x + w)
        if k == "callout":
            x, w = self.X(it["s"]), it["d"] * self.day_w
            ch = self.row_h * 0.78
            return dict(x=x, y=cy - ch / 2, w=w, h=ch, cy=cy, left=x, right=x + w)
        raise ValueError(k)

    def draw_link(self, a, b, kind="FS"):
        pa, pb = self.geo[a], self.geo[b]
        items = self.plan["items"]
        crit = items[a].get("crit") and items[b].get("crit")
        color = CRITICAL if crit else self.t["link"]
        ay, by = pa["cy"], pb["cy"]
        if kind == "SS":
            ax, bx = pa["left"], pb["left"]
            px = min(ax, bx) - 9
            pts = [(ax, ay), (px, ay), (px, by), (bx, by)]
        else:
            ax, bx = pa["right"], pb["left"]
            if bx - ax >= 16:
                mx = ax + 8
                pts = [(ax, ay), (mx, ay), (mx, by), (bx, by)]
            else:
                ym = ay + self.row_h / 2 if by > ay else ay - self.row_h / 2
                pts = [(ax, ay), (ax + 8, ay), (ax + 8, ym), (bx - 10, ym), (bx - 10, by), (bx, by)]
        tip = pts[-1]
        pts[-1] = (tip[0] - 5, tip[1])
        width = self.t["link_w"] * (1.3 if crit else 1)
        d = rounded_path(pts, 4 if self.t["link_round"] else 0)
        anim = ' class="fade" style="animation-delay:%.2fs"' % (0.9 + 0.05 * b) if self.animate else ""
        self.out.append('<g%s><path d="%s" fill="none" stroke="%s" stroke-width="%.2f" stroke-linejoin="round"/>'
                        '<path d="M%.1f,%.1f L%.1f,%.1f L%.1f,%.1f Z" fill="%s"/></g>'
                        % (anim, d, color, width, tip[0], tip[1], tip[0] - 6, tip[1] - 3.5, tip[0] - 6, tip[1] + 3.5, color))

    def draw_item(self, i, it):
        g, t, o = self.geo[i], self.t, self.out
        k = it["k"]
        fill = self.fill_of(it)
        anim = ' class="rise" style="animation-delay:%.2fs"' % (0.15 + 0.06 * i) if self.animate else ""
        o.append("<g%s>" % anim)
        if k == "task":
            self.draw_task(i, it, g, fill)
        elif k == "milestone":
            pts = milestone_points(t["ms"], g["cx"], g["cy"], g["w"])
            if it.get("crit"):
                o.append('<polygon points="%s" fill="none" stroke="%s" stroke-opacity=".45" stroke-width="5" stroke-linejoin="round"/>'
                         % (poly(pts), CRITICAL))
            o.append('<polygon points="%s" fill="%s" stroke="%s" stroke-width="1" stroke-linejoin="round"/>'
                     % (poly(pts), fill, fill))
            if self.labels and it.get("n"):
                o.append(self.text(g["right"] + 6, g["cy"] + self.fs * 0.35, it["n"], t["secondary"], weight=500))
        elif k == "summary":
            pts = summary_points(t["summary_style"], g["x"], g["y"], g["w"], g["h"])
            o.append('<polygon points="%s" fill="%s"/>' % (poly(pts), fill))
            if self.labels and it.get("n"):
                o.append(self.text(g["x"], g["y"] - 4, it["n"], t["secondary"], weight=650))
        elif k == "callout":
            border = darker(fill, 0.85)
            px, py = it["point"]
            px, py = self.X(px), self.row_cy(py)
            # The pointer leaves from whichever edge faces the point.
            if py < g["y"]:
                bx = min(max(px, g["x"] + 14), g["x"] + g["w"] - 14)
                base = [(bx - 6, g["y"] + 1), (bx + 6, g["y"] + 1)]
                seam = (bx - 5, g["y"], 10, 2)
            else:
                base = [(g["x"] + 1, g["cy"] - 5), (g["x"] + 1, g["cy"] + 5)]
                seam = (g["x"], g["cy"] - 5, 2, 10)
            o.append('<polygon points="%s" fill="%s" stroke="%s" stroke-linejoin="round"/>'
                     % (poly([base[0], (px, py), base[1]]), fill, border))
            o.append('<rect x="%.1f" y="%.1f" width="%.1f" height="%.1f" rx="5" fill="%s" stroke="%s"/>'
                     % (g["x"], g["y"], g["w"], g["h"], fill, border))
            o.append('<rect x="%.1f" y="%.1f" width="%.1f" height="%.1f" fill="%s"/>' % (*seam, fill))
            o.append(self.text(g["x"] + 9, g["cy"] + self.fs * 0.35, it["n"], label_on(fill), size=self.fs - 0.5))
        if k == "task" and it.get("repeats"):
            # Only the first occurrence has the name and badges.
            every, times = it["repeats"]
            for n in range(1, times):
                o.append('<rect x="%.1f" y="%.1f" width="%.1f" height="%.1f" rx="%.1f" fill="%s"/>'
                         % (g["x"] + n * every * self.day_w, g["y"], g["w"], g["h"], corner_radius(t, g["h"]), fill))
        if it.get("deadline") is not None:
            self.draw_deadline(it, g)
        o.append("</g>")

    def draw_task(self, i, it, g, fill):
        t, o = self.t, self.out
        x, y, w, h = g["x"], g["y"], g["w"], g["h"]
        r = corner_radius(t, h)
        if it.get("baseline"):
            bs, bd = it["baseline"]
            bx = self.X(bs)
            late = bs + bd < it["s"] + it["d"]
            o.append('<rect x="%.1f" y="%.1f" width="%.1f" height="3" rx="1.5" fill="%s" fill-opacity=".45" stroke="%s" stroke-width="%s"/>'
                     % (bx, y + h + 2.5, bd * self.day_w, t["secondary"], CRITICAL if late else "none", "0.8" if late else "0"))
        if it.get("crit"):
            o.append('<rect x="%.1f" y="%.1f" width="%.1f" height="%.1f" rx="%.1f" fill="none" stroke="%s" stroke-opacity=".45" stroke-width="3"/>'
                     % (x - 2.5, y - 2.5, w + 5, h + 5, r + 2.5 if r else 1, CRITICAL))
        o.append('<rect x="%.1f" y="%.1f" width="%.1f" height="%.1f" rx="%.1f" fill="%s"/>' % (x, y, w, h, r, fill))
        p = it.get("p", 0)
        if p > 0:
            cid = "%s-c%d" % (self.uid, i)
            o.append('<clipPath id="%s"><rect x="%.1f" y="%.1f" width="%.1f" height="%.1f" rx="%.1f"/></clipPath>' % (cid, x, y, w, h, r))
            if t["progress"] == "darken":
                o.append('<rect x="%.1f" y="%.1f" width="%.1f" height="%.1f" fill="#000" fill-opacity=".2" clip-path="url(#%s)"/>'
                         % (x, y, w * p, h, cid))
            else:
                o.append('<rect x="%.1f" y="%.1f" width="%.1f" height="%.1f" fill="#FFF" fill-opacity=".45" clip-path="url(#%s)"/>'
                         % (x + w * p, y, w * (1 - p), h, cid))
        elif t["progress"] == "lighten":
            o.append('<rect x="%.1f" y="%.1f" width="%.1f" height="%.1f" rx="%.1f" fill="#FFF" fill-opacity=".45"/>' % (x, y, w, h, r))
        ink = label_on(fill)
        # Marker chips at the leading end, resource badges at the trailing
        # end, the label between them, as the app lays a bar out.
        left = x + max(5, r * 0.6)
        chip = h * 0.66
        for key, level in it.get("mk", []):
            m = MARKERS[key]
            strength = 1 if not m["levels"] else 0.45 + 0.55 * (level + 1) / len(m["levels"])
            cy = y + h / 2
            o.append('<rect x="%.1f" y="%.1f" width="%.1f" height="%.1f" rx="%.1f" fill="%s" fill-opacity="%.2f" stroke="#FFFFFF" stroke-opacity=".7" stroke-width=".8"/>'
                     % (left, cy - chip / 2, chip, chip, chip * 0.26, m["color"], strength))
            o.append(glyph(m["glyph"], left + chip / 2, cy, chip, "#FFFFFF"))
            if it.get("ai"):
                o.append(sparkle(left + chip, cy - chip / 2, chip * 0.32))
            left += chip + 3
        right = x + w - 4
        rad = h * 0.36
        for key in reversed(it.get("res", [])):
            ini, color, _ = self.plan["resources"][key]
            cx = right - rad
            o.append('<circle cx="%.1f" cy="%.1f" r="%.1f" fill="%s" stroke="#FFFFFF" stroke-width="1"/>' % (cx, y + h / 2, rad, color))
            o.append('<text x="%.1f" y="%.1f" font-size="%.1f" font-weight="700" text-anchor="middle" fill="#FFFFFF">%s</text>'
                     % (cx, y + h / 2 + rad * 0.36, rad * 0.95, ini))
            right -= rad * 2 + 2
        if self.labels and it.get("n"):
            space = right - left - 2
            if text_width(it["n"], self.fs) <= space:
                o.append(self.text(left + 1, y + h / 2 + self.fs * 0.35, it["n"], ink, weight=500))
            else:
                o.append(self.text(x + w + 6, y + h / 2 + self.fs * 0.35, it["n"], t["secondary"], weight=500))

    def draw_selection(self, i):
        g, o = self.geo[i], self.out
        x, y, w, h = g["x"] - 3, g["y"] - 3, g["w"] + 6, g["h"] + 6
        o.append('<rect x="%.1f" y="%.1f" width="%.1f" height="%.1f" rx="3" fill="none" stroke="%s" stroke-width="1.5"/>' % (x, y, w, h, ACCENT))
        for hx in (x, x + w / 2, x + w):
            for hy in (y, y + h / 2, y + h):
                if hx == x + w / 2 and hy == y + h / 2:
                    continue
                o.append('<rect x="%.1f" y="%.1f" width="6" height="6" fill="#FFFFFF" stroke="%s" stroke-width="1.2"/>' % (hx - 3, hy - 3, ACCENT))
        # The two connect handles: hollow at the start, filled at the finish.
        o.append('<circle cx="%.1f" cy="%.1f" r="4" fill="#FFFFFF" stroke="%s" stroke-width="1.5"/>' % (x - 10, y + h / 2, ACCENT))
        o.append('<circle cx="%.1f" cy="%.1f" r="4" fill="%s"/>' % (x + w + 10, y + h / 2, ACCENT))

    def draw_util(self):
        t, o = self.t, self.out
        res = self.plan["resources"]
        order = list(res.keys())
        top = self.rows_bottom
        o.append('<line x1="0" y1="%.1f" x2="%.1f" y2="%.1f" stroke="%s"/>' % (top, self.width, top, self.line_color(0.45)))
        o.append(self.text(8, top + 15, "Resource utilisation", t["secondary"], size=self.fs - 1, weight=650))
        base, plot_h = top + self.util_h - 10, self.util_h - 34
        demand = []
        for d in range(self.days):
            per = {}
            if not self.weekend(d):
                for it in self.plan["items"]:
                    if it["k"] == "task" and it["s"] <= d < it["s"] + it["d"]:
                        for key in it.get("res", []):
                            per[key] = per.get(key, 0) + 1
            demand.append(per)
        cap = len(order)
        top_value = max([cap] + [sum(p.values()) for p in demand]) + 0.5
        unit = plot_h / top_value
        pid = self.uid + "-hatch"
        o.append('<pattern id="%s" width="5" height="5" patternUnits="userSpaceOnUse" patternTransform="rotate(45)">'
                 '<rect width="2" height="5" fill="%s" fill-opacity=".85"/></pattern>' % (pid, CRITICAL))
        for v in range(1, int(top_value) + 1):
            y = base - v * unit
            o.append('<line x1="%.1f" y1="%.1f" x2="%.1f" y2="%.1f" stroke="%s" stroke-dasharray="2 3"/>' % (self.day_w, y, self.width, y, self.line_color(0.18)))
        for d, per in enumerate(demand):
            y = base
            x = self.X(d) + 2
            for key in order:
                n = per.get(key, 0)
                if not n:
                    continue
                hgt = n * unit
                y -= hgt
                o.append('<rect x="%.1f" y="%.1f" width="%.1f" height="%.1f" fill="%s"/>' % (x, y, self.day_w - 4, hgt, res[key][1]))
                if n > 1:
                    o.append('<rect x="%.1f" y="%.1f" width="%.1f" height="%.1f" fill="url(#%s)"/>' % (x, y, self.day_w - 4, hgt, pid))
        # Capacity: a dashed step line, dropping to zero on non-working days.
        pts = []
        for d in range(self.days):
            c = 0 if self.weekend(d) else cap
            y = base - c * unit
            pts += [(self.X(d), y), (self.X(d + 1), y)]
        o.append('<polyline points="%s" fill="none" stroke="%s" stroke-width="1.3" stroke-dasharray="4 3"/>'
                 % (poly(pts), t["secondary"]))
        for v in range(1, int(top_value) + 1):
            y = base - v * unit
            o.append('<rect x="2" y="%.1f" width="%.1f" height="11" rx="2" fill="%s"/>' % (y - 6, self.day_w - 5, t["page"]))
            o.append(self.text(self.day_w - 5, y + 3.5, str(v), t["secondary"], size=self.fs - 2.5, anchor="end"))
        o.append('<line x1="0" y1="%.1f" x2="%.1f" y2="%.1f" stroke="%s"/>' % (base, self.width, base, self.line_color(0.45)))

    def draw_legend(self):
        t, o = self.t, self.out
        y0 = self.rows_bottom + self.util_h
        o.append('<rect x="0" y="%.1f" width="%.1f" height="%.1f" fill="%s"/>'
                 % (y0, self.width, self.legend_h + 6, mix(t["page"], t["grid"], 0.05)))
        o.append('<line x1="0" y1="%.1f" x2="%.1f" y2="%.1f" stroke="%s"/>' % (y0, self.width, y0, self.line_color(0.45)))
        used = []
        for it in self.plan["items"]:
            for key, _ in it.get("mk", []):
                if key not in used:
                    used.append(key)
        x, cy = 10, y0 + self.legend_h / 2 + 2
        chip = 13
        for key in used:
            m = MARKERS[key]
            o.append('<rect x="%.1f" y="%.1f" width="%d" height="%d" rx="3.4" fill="%s"/>' % (x, cy - chip / 2, chip, chip, m["color"]))
            o.append(glyph(m["glyph"], x + chip / 2, cy, chip, "#FFFFFF"))
            label = m["name"]
            o.append(self.text(x + chip + 6, cy + 3.6, label, label_on(t["page"]), size=self.fs - 1, weight=650))
            lx = x + chip + 6 + text_width(label, self.fs - 1, 650) + 6
            o.append(self.text(lx, cy + 3.6, m["description"], t["secondary"], size=self.fs - 1))
            x = lx + text_width(m["description"], self.fs - 1) + 22

    def text(self, x, y, s, color, size=None, weight=400, anchor="start"):
        return ('<text x="%.1f" y="%.1f" font-size="%.1f" font-weight="%d" fill="%s"%s>%s</text>'
                % (x, y, size or self.fs, weight, color, ' text-anchor="%s"' % anchor if anchor != "start" else "", escape(s)))


# ---------------------------------------------------------------- plans --

TEAM = {
    "AK": ("AK", "#14A39A", "Aiko Kimura"),
    "JM": ("JM", "#7C5CD6", "Jonas Meyer"),
    "RS": ("RS", "#E9772E", "Rosa Silva"),
}

# The hero's plan: a ledger migration, part-way through its build phase.
HERO_PLAN = dict(
    resources=TEAM,
    items=[
        dict(k="summary", n="Discovery", r=0, s=0, d=11),
        dict(k="task", n="Interviews", r=1, s=0, d=6, res=["AK"], p=1),
        dict(k="task", n="Ledger audit", r=2, s=3, d=8, res=["JM"], p=1, crit=True, mk=[("test", 0)]),
        dict(k="milestone", n="Scope signed off", r=3, s=11, crit=True),
        dict(k="summary", n="Build", r=4, s=11, d=19),
        dict(k="task", n="Posting engine", r=5, s=11, d=11, res=["JM", "RS"], p=0.8, crit=True, mk=[("risk", 2)], ai=True),
        dict(k="task", n="Reconciliation", r=6, s=14, d=9, res=["AK"], p=0.5, mk=[("vendor", 0)]),
        dict(k="callout", n="Vendor sandbox due 30 Sep", r=6, s=24.2, d=7.6, point=(23, 6)),
        dict(k="task", n="Rehearsal", r=7, s=22, d=7, res=["RS", "AK"], crit=True),
        dict(k="milestone", n="Go live", r=8, s=30, crit=True),
    ],
    links=[(1, 2, "SS"), (2, 3), (3, 5), (5, 6, "SS"), (5, 8), (8, 9)],
)

# A small plan in two phases, for the theme gallery: every theme draws the
# same one so they compare like for like.
THEME_PLAN = dict(
    resources=TEAM,
    items=[
        dict(k="summary", n="Design", r=0, s=0, d=7, phase=0),
        dict(k="task", n="Research", r=1, s=0, d=4, phase=0, p=1),
        dict(k="task", n="Prototype", r=2, s=3, d=4, phase=0, p=0.6),
        dict(k="milestone", n="Review", r=3, s=7),
        dict(k="summary", n="Build", r=4, s=7, d=7, phase=1),
        dict(k="task", n="Core", r=5, s=7, d=5, phase=1, p=0.2),
        dict(k="task", n="Polish", r=6, s=10, d=4, phase=1),
        dict(k="milestone", n="Launch", r=7, s=14),
    ],
    links=[(1, 2, "SS"), (2, 3), (3, 5), (5, 6, "SS"), (6, 7)],
)

# The two ends of the spectrum: a slide-style sketch, and a working plan.
CARTOON_PLAN = dict(
    resources={},
    items=[
        dict(k="task", n="Discover", r=0, s=0, d=5, phase=0, p=1),
        dict(k="task", n="Design", r=1, s=4, d=6, phase=1, p=1),
        dict(k="task", n="Build", r=2, s=9, d=9, phase=2, p=0.35),
        dict(k="task", n="Launch", r=3, s=17, d=4, phase=3),
        dict(k="milestone", n="Live", r=4, s=21),
        dict(k="callout", n="We are here", r=3, s=6.5, d=5.2, point=(12, 2.3)),
    ],
    links=[],
)

FORMAL_PLAN = dict(
    resources=TEAM,
    items=[
        dict(k="summary", n="Requirements", r=0, s=0, d=8),
        dict(k="task", n="Workshops", r=1, s=0, d=4, res=["AK"], p=1),
        dict(k="task", n="Spec", r=2, s=3, d=5, res=["JM"], p=1, crit=True),
        dict(k="milestone", n="Spec approved", r=3, s=8, crit=True),
        dict(k="summary", n="Implementation", r=4, s=8, d=17),
        dict(k="task", n="Data model", r=5, s=8, d=5, res=["JM"], p=0.9, crit=True),
        dict(k="task", n="API", r=6, s=13, d=6, res=["JM", "RS"], p=0.3, crit=True, mk=[("risk", 1)]),
        dict(k="task", n="UI", r=7, s=11, d=8, res=["AK"], p=0.4),
        dict(k="task", n="Migration", r=8, s=14, d=6, res=["RS"], mk=[("test", 0)]),
        dict(k="task", n="Integration", r=9, s=19, d=6, res=["AK", "RS"], crit=True),
        dict(k="summary", n="Release", r=10, s=25, d=8),
        dict(k="task", n="Beta", r=11, s=25, d=5, res=["AK"], crit=True),
        dict(k="task", n="Docs", r=12, s=25, d=4, res=["JM"]),
        dict(k="milestone", n="GA", r=13, s=31, crit=True),
    ],
    links=[(1, 2, "SS"), (2, 3), (3, 5), (5, 6), (5, 7, "SS"), (5, 8), (6, 9), (7, 9), (9, 11), (11, 13), (9, 12)],
)

# Three teams' work in lanes, with a weekly meeting, a deadline that's met,
# and one that's missed by two days.
LANES_PLAN = dict(
    resources=TEAM,
    lanes=[("Marketing", 0, 0, 3), ("Product", 1, 3, 3), ("Suppliers", 4, 6, 2)],
    items=[
        dict(k="task", n="Weekly check-in", r=0, s=1, d=1, color="#4A90D9", repeats=(7, 4)),
        dict(k="task", n="Campaign", r=1, s=2, d=10, res=["AK"], p=0.6, color="#4A90D9"),
        dict(k="task", n="Press kit", r=2, s=14, d=5, res=["AK"], color="#4A90D9", deadline=20),
        dict(k="task", n="Design", r=3, s=0, d=5, res=["JM"], p=1, color="#50B86C"),
        dict(k="task", n="Mobile app", r=4, s=7, d=12, res=["JM", "RS"], p=0.3, color="#50B86C", deadline=16),
        dict(k="milestone", n="Launch", r=5, s=21),
        dict(k="task", n="Packaging", r=6, s=4, d=8, p=0.5, color="#8E6AC8"),
        dict(k="task", n="Shop fit-out", r=7, s=14, d=10, res=["RS"], color="#8E6AC8", deadline=25),
    ],
    links=[(3, 4), (4, 5), (6, 7)],
)

# Levelling: Aiko is on two tasks at once, and then isn't.
LEVEL_BEFORE = dict(
    resources={"AK": TEAM["AK"], "JM": TEAM["JM"]},
    items=[
        dict(k="task", n="API design", r=0, s=0, d=5, res=["AK"]),
        dict(k="task", n="Schema", r=1, s=2, d=4, res=["AK"]),
        dict(k="task", n="Client SDK", r=2, s=0, d=9, res=["JM"]),
        dict(k="task", n="Docs", r=3, s=7, d=3, res=["AK"]),
    ],
    links=[],
)
LEVEL_AFTER = dict(
    resources=LEVEL_BEFORE["resources"],
    items=[
        dict(k="task", n="API design", r=0, s=0, d=5, res=["AK"]),
        dict(k="task", n="Schema", r=1, s=7, d=4, res=["AK"]),
        dict(k="task", n="Client SDK", r=2, s=0, d=9, res=["JM"]),
        dict(k="task", n="Docs", r=3, s=11, d=3, res=["AK"]),
    ],
    links=[],
)


# -------------------------------------------------------------- outputs --

STYLE = """
<style>
  text { font-family: %s; }
  .rise { animation: rise .6s cubic-bezier(.2,.8,.2,1) both; }
  .fade { animation: fade .5s ease-out both; }
  @keyframes rise { from { opacity: 0; transform: translateX(-10px); } to { opacity: 1; transform: none; } }
  @keyframes fade { from { opacity: 0; } to { opacity: 1; } }
  @media (prefers-reduced-motion: reduce) { .rise, .fade { animation: none; } }
</style>""" % FONT


def svg(width, height, body, label):
    return ('<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 %.0f %.0f" width="%.0f" height="%.0f" role="img" aria-label="%s">\n'
            '<!-- Generated by website/tools/draw_illustrations.py; edit that, not this. -->%s\n%s\n</svg>\n'
            % (width, height, width, height, escape(label), STYLE, body))


def write(name, content):
    with open(os.path.join(OUT, name), "w") as f:
        f.write(content)
    print("wrote", name)


def page_svg(page, label, radius=0):
    body = page.draw()
    if radius:
        body = ('<clipPath id="%s-r"><rect width="%.1f" height="%.1f" rx="%d"/></clipPath><g clip-path="url(#%s-r)">%s</g>'
                % (page.uid, page.width, page.height, radius, page.uid, body))
    return svg(page.width, page.height, body, label)


def hero():
    """The app window, with a plan open and a task selected."""
    W, H = 1200, 680
    side, insp, bar = 188, 214, 52
    page = Page("classic", HERO_PLAN, days=34, day_w=21, row_h=34, today=20.5, util=True, legend=True,
                selected=5, animate=True, uid="hero")
    body = page.draw()
    px, py = side + (W - side - insp - page.width) / 2, bar + 32 + 20
    o = []
    o.append('<defs><filter id="shadow" x="-10%%" y="-10%%" width="120%%" height="130%%">'
             '<feDropShadow dx="0" dy="1" stdDeviation="2.5" flood-color="#000" flood-opacity=".14"/></filter>'
             '<clipPath id="win"><rect width="%d" height="%d" rx="12"/></clipPath></defs>' % (W, H))
    o.append('<g clip-path="url(#win)">')
    o.append('<rect width="%d" height="%d" fill="#E3E4E8"/>' % (W, H))
    # Title bar and toolbar.
    o.append('<rect width="%d" height="%d" fill="#F7F7F8"/><line x1="0" y1="%d" x2="%d" y2="%d" stroke="#D9DADE"/>' % (W, bar, bar, W, bar))
    for i, c in enumerate(("#FF5F57", "#FEBC2E", "#28C840")):
        o.append('<circle cx="%d" cy="26" r="6" fill="%s"/>' % (22 + i * 20, c))
    o.append('<text x="100" y="23" font-size="13" font-weight="650" fill="#1D1D1F">Ledger Migration</text>')
    o.append('<text x="100" y="38" font-size="10.5" fill="#86868B">Edited</text>')
    tb = []
    x = 380
    for w in (28, 28, 0, 28, 46, 28, 0, 28, 28, 0, 28, 28, 28, 28, 28):
        if w == 0:
            x += 12
            continue
        tb.append((x, w))
        x += w + 4
    for i, (x, w) in enumerate(tb):
        on = i in (7, 9)
        o.append('<rect x="%d" y="13" width="%d" height="26" rx="6" fill="%s"/>' % (x, w, "#DDE9FB" if on else "#EDEDF0"))
    icons = [
        lambda x: '<path d="M%d 26 l5-4 v8 z M%d 26 h8 a4 4 0 0 1 0 8" fill="none" stroke="#555" stroke-width="1.4"/>' % (x + 7, x + 9),
        lambda x: '<path d="M%d 26 l-5-4 v8 z M%d 26 h-8 a4 4 0 0 0 0 8" fill="none" stroke="#555" stroke-width="1.4"/>' % (x + 21, x + 19),
        lambda x: '<path d="M%d 26 h10" stroke="#555" stroke-width="1.6"/>' % (x + 9),
        lambda x: '<text x="%d" y="30" font-size="10.5" text-anchor="middle" fill="#333">100%%</text>' % (x + 23),
        lambda x: '<path d="M%d 26 h10 M%d 21 v10" stroke="#555" stroke-width="1.6"/>' % (x + 9, x + 14),
        lambda x: '<path d="M%d 22 h12 M%d 30 h12" stroke="#555" stroke-width="1.6"/>' % (x + 8, x + 8),
        lambda x: '<path d="M%d 20 h12 M%d 26 h12 M%d 32 h12" stroke="#555" stroke-width="1.3"/>' % (x + 8, x + 8, x + 8),
        lambda x: '<rect x="%d" y="20" width="14" height="12" rx="2" fill="none" stroke="%s" stroke-width="1.4"/><path d="M%d 24 h8" stroke="%s" stroke-width="2"/>' % (x + 7, ACCENT, x + 10, ACCENT),
        lambda x: '<path d="M%d 22 h6 M%d 26 h10 M%d 30 h5" stroke="#555" stroke-width="2" stroke-linecap="round"/>' % (x + 8, x + 11, x + 14),
        lambda x: '<path d="M%d 32 l4 -8 l4 4 l4 -8" fill="none" stroke="%s" stroke-width="1.6" stroke-linejoin="round"/>' % (x + 7, CRITICAL),
        lambda x: '<path d="M%d 31 v-4 M%d 31 v-9 M%d 31 v-6" stroke="#555" stroke-width="3"/>' % (x + 9, x + 14, x + 19),
        lambda x: '<path d="M%d 22 v8 M%d 22 v8 M%d 22 v8" stroke="#555" stroke-width="3" stroke-dasharray="2 1"/>' % (x + 9, x + 14, x + 19),
        lambda x: '<path d="M%d 30 h14 M%d 24 h8" stroke="#555" stroke-width="2"/>' % (x + 7, x + 7),
        lambda x: '<rect x="%d" y="19" width="14" height="14" rx="2.5" fill="none" stroke="#555" stroke-width="1.4"/><path d="M%d 19 v14" stroke="#555" stroke-width="1.4"/>' % (x + 7, x + 16),
    ]
    for (x, w), icon in zip(tb, icons):
        o.append(icon(x))

    # Left column: objects, resources, markers, then the assistant.
    o.append('<rect x="0" y="%d" width="%d" height="%d" fill="#F2F2F4"/><line x1="%d" y1="%d" x2="%d" y2="%d" stroke="#D9DADE"/>'
             % (bar, side, H - bar, side, bar, side, H))

    def heading(y, s):
        o.append('<text x="14" y="%d" font-size="10" font-weight="700" letter-spacing=".6" fill="#8A8A8E">%s</text>' % (y, s))

    heading(bar + 22, "OBJECTS")
    tiles = ["Task", "Milestone", "Summary", "Text", "Callout", "Time Bar"]
    for i, name in enumerate(tiles):
        tx, ty = 12 + (i % 2) * 84, bar + 32 + (i // 2) * 54
        o.append('<rect x="%d" y="%d" width="78" height="48" rx="7" fill="#FFFFFF" stroke="#E2E2E6"/>' % (tx, ty))
        cx, cy = tx + 39, ty + 18
        if name == "Task":
            o.append('<rect x="%d" y="%d" width="34" height="10" rx="3" fill="#4A90D9"/>' % (cx - 17, cy - 5))
        elif name == "Milestone":
            o.append('<polygon points="%s" fill="#E0533D"/>' % poly(milestone_points("triangle", cx, cy, 13)))
        elif name == "Summary":
            o.append('<polygon points="%s" fill="#3A3F4B"/>' % poly(summary_points("bracket", cx - 18, cy - 5, 36, 10)))
        elif name == "Text":
            o.append('<text x="%d" y="%d" font-size="15" font-weight="600" text-anchor="middle" fill="#222">Aa</text>' % (cx, cy + 5))
        elif name == "Callout":
            o.append('<path d="M%d %d h28 a3 3 0 0 1 3 3 v8 a3 3 0 0 1 -3 3 h-18 l-6 5 v-5 h-4 a3 3 0 0 1 -3 -3 v-8 a3 3 0 0 1 3 -3 z" fill="#FFF3B8" stroke="#D9CB8A"/>' % (cx - 14, cy - 8))
        else:
            o.append('<path d="M%d %d v22" stroke="#F5A623" stroke-width="3"/>' % (cx, cy - 11))
        o.append('<text x="%d" y="%d" font-size="10" text-anchor="middle" fill="#3A3A3C">%s</text>' % (cx, ty + 41, name))
    y = bar + 32 + 3 * 54 + 22
    heading(y, "RESOURCES")
    for i, key in enumerate(TEAM):
        ini, color, name = TEAM[key]
        ry = y + 18 + i * 24
        o.append('<circle cx="24" cy="%d" r="8.5" fill="%s"/><text x="24" y="%d" font-size="7.5" font-weight="700" text-anchor="middle" fill="#fff">%s</text>' % (ry, color, ry + 2.7, ini))
        o.append('<text x="40" y="%d" font-size="11.5" fill="#1D1D1F">%s</text>' % (ry + 4, name))
    y += 18 + 3 * 24 + 14
    heading(y, "MARKERS")
    for i, key in enumerate(("risk", "test", "vendor")):
        m = MARKERS[key]
        ry = y + 18 + i * 24
        o.append('<rect x="16" y="%d" width="16" height="16" rx="4" fill="%s"/>' % (ry - 8, m["color"]))
        o.append(glyph(m["glyph"], 24, ry, 16, "#fff"))
        o.append('<text x="40" y="%d" font-size="11.5" fill="#1D1D1F">%s</text>' % (ry + 4, m["name"]))
    y += 18 + 3 * 24 + 4
    o.append('<line x1="0" y1="%d" x2="%d" y2="%d" stroke="#D9DADE"/>' % (y, side, y))
    heading(y + 20, "ASSISTANT")
    # The request, then the reply that set the marker on "Posting engine".
    def bubble(x, y, w, lines, fill, ink):
        h = 10 + 13 * len(lines)
        o.append('<rect x="%d" y="%d" width="%d" height="%d" rx="9" fill="%s"/>' % (x, y, w, h, fill))
        for j, line in enumerate(lines):
            o.append('<text x="%d" y="%d" font-size="10.2" fill="%s">%s</text>' % (x + 9, y + 17 + j * 13, ink, escape(line)))
        return y + h + 8
    by = bubble(40, y + 30, 136, ["Rate the risk on the", "build phase's tasks."], ACCENT, "#FFFFFF")
    by = bubble(12, by, 164, ["Marked “Posting engine”", "Risk: High. It rewrites the", "ledger's rounding path,", "which has no tests."], "#E5E5EA", "#1D1D1F")
    o.append('<rect x="12" y="%d" width="164" height="26" rx="13" fill="#FFFFFF" stroke="#D9DADE"/>' % (H - 38))
    o.append('<text x="24" y="%d" font-size="10.5" fill="#A1A1A6">Ask about this plan…</text>' % (H - 21))

    # Tab strip and workspace.
    cx0, cx1 = side, W - insp
    o.append('<rect x="%d" y="%d" width="%d" height="32" fill="#EBEBEE"/><line x1="%d" y1="%d" x2="%d" y2="%d" stroke="#D9DADE"/>'
             % (cx0, bar, cx1 - cx0, cx0, bar + 32, cx1, bar + 32))
    o.append('<text x="%d" y="%d" font-size="15" fill="#6E6E73">+</text>' % (cx0 + 12, bar + 22))
    for i, (name, w) in enumerate((("Plan", 76), ("Steering deck", 110), ("Budget", 72))):
        tx = cx0 + 34 + sum((76, 110, 72)[:i]) + i * 4
        on = i == 0
        o.append('<rect x="%d" y="%d" width="%d" height="24" rx="6" fill="%s"%s/>' % (tx, bar + 4, w, "#FFFFFF" if on else "none", ' stroke="#D9DADE"' if on else ""))
        o.append('<text x="%d" y="%d" font-size="11" font-weight="%d" text-anchor="middle" fill="%s">%s</text>'
                 % (tx + w / 2, bar + 20, 600 if on else 400, "#1D1D1F" if on else "#6E6E73", name))
    o.append('<g transform="translate(%.1f %.1f)"><rect width="%.1f" height="%.1f" fill="#FFF" filter="url(#shadow)"/>%s'
             '<rect width="%.1f" height="%.1f" fill="none" stroke="#C9CACF" stroke-width=".8"/></g>'
             % (px, py, page.width, page.height, body, page.width, page.height))

    # Inspector, open on the selected task's Schedule tab.
    ix = W - insp
    o.append('<rect x="%d" y="%d" width="%d" height="%d" fill="#F6F6F8"/><line x1="%d" y1="%d" x2="%d" y2="%d" stroke="#D9DADE"/>'
             % (ix, bar, insp, H - bar, ix, bar, ix, H))
    o.append('<rect x="%d" y="%d" width="%d" height="24" rx="6" fill="#E6E6EA"/>' % (ix + 14, bar + 12, insp - 28))
    seg = (insp - 28) / 3
    o.append('<rect x="%.1f" y="%d" width="%.1f" height="20" rx="5" fill="#FFFFFF"/>' % (ix + 14 + 2 * seg + 2, bar + 14, seg - 4))
    for i, s in enumerate(("Text", "Style", "Schedule")):
        o.append('<text x="%.1f" y="%d" font-size="10.5" font-weight="%d" text-anchor="middle" fill="#1D1D1F">%s</text>'
                 % (ix + 14 + seg * i + seg / 2, bar + 28, 600 if i == 2 else 400, s))
    y = bar + 60

    def group(title):
        nonlocal y
        o.append('<text x="%d" y="%d" font-size="10.5" font-weight="700" fill="#1D1D1F">%s</text>' % (ix + 14, y, title))
        y += 20

    def row(label, value, field=True):
        nonlocal y
        o.append('<text x="%d" y="%d" font-size="10.5" fill="#6E6E73">%s</text>' % (ix + 14, y, label))
        if field:
            o.append('<rect x="%d" y="%d" width="112" height="19" rx="4" fill="#FFFFFF" stroke="#D9DADE"/>' % (ix + 88, y - 13))
        o.append('<text x="%d" y="%d" font-size="10.5" fill="#1D1D1F">%s</text>' % (ix + 94 if field else ix + 88, y, value))
        y += 25

    def rule():
        nonlocal y
        o.append('<line x1="%d" y1="%d" x2="%d" y2="%d" stroke="#E0E0E4"/>' % (ix + 14, y - 8, W - 14, y - 8))
        y += 10

    group("Posting engine")
    row("Start", "Fri 18 Sep 2026")
    row("Duration", "11 days")
    row("Finish", "Mon 28 Sep 2026", field=False)
    row("Complete", "80%")
    row("Slack", "0 days · critical", field=False)
    rule()
    group("Resources")
    for key in ("JM", "RS"):
        ini, color, name = TEAM[key]
        o.append('<circle cx="%d" cy="%d" r="8" fill="%s"/><text x="%d" y="%d" font-size="7" font-weight="700" text-anchor="middle" fill="#fff">%s</text>'
                 % (ix + 22, y - 4, color, ix + 22, y - 1.5, ini))
        o.append('<text x="%d" y="%d" font-size="10.5" fill="#1D1D1F">%s</text><text x="%d" y="%d" font-size="10.5" text-anchor="end" fill="#6E6E73">100%%</text>'
                 % (ix + 36, y, name, W - 16, y))
        y += 23
    o.append('<text x="%d" y="%d" font-size="10.5" fill="%s">+ Allocate…</text>' % (ix + 14, y, ACCENT))
    y += 26
    rule()
    group("Markers")
    m = MARKERS["risk"]
    o.append('<rect x="%d" y="%d" width="14" height="14" rx="3.5" fill="%s"/>' % (ix + 14, y - 11, m["color"]))
    o.append(glyph("bang", ix + 21, y - 4, 14, "#fff"))
    o.append(sparkle(ix + 28, y - 11, 4.5))
    o.append('<text x="%d" y="%d" font-size="10.5" fill="#1D1D1F">Risk</text>' % (ix + 36, y))
    o.append('<rect x="%d" y="%d" width="70" height="19" rx="4" fill="#FFFFFF" stroke="#D9DADE"/>' % (W - 84, y - 13))
    o.append('<text x="%d" y="%d" font-size="10.5" fill="#1D1D1F">High</text><path d="M%d %d l3 3 l3 -3" fill="none" stroke="#6E6E73" stroke-width="1.2"/>'
             % (W - 77, y, W - 26, y - 5))
    y += 22
    for line in ("Rewrites the ledger's rounding", "path; no tests around it.", "Set by the assistant"):
        o.append('<text x="%d" y="%d" font-size="9.8" fill="#86868B"%s>%s</text>'
                 % (ix + 14, y, ' font-style="italic"' if line.startswith("Set") else "", escape(line)))
        y += 14
    y += 6
    for key in ("test", "vendor"):
        m = MARKERS[key]
        o.append('<rect x="%d" y="%d" width="14" height="14" rx="3.5" fill="%s" fill-opacity=".35"/>' % (ix + 14, y - 11, m["color"]))
        o.append(glyph(m["glyph"], ix + 21, y - 4, 14, "#fff"))
        o.append('<text x="%d" y="%d" font-size="10.5" fill="#1D1D1F">%s</text>' % (ix + 36, y, m["name"]))
        o.append('<rect x="%d" y="%d" width="26" height="15" rx="7.5" fill="#E0E0E4"/><circle cx="%d" cy="%d" r="6" fill="#fff"/>'
                 % (W - 42, y - 11, W - 34, y - 3.5))
        y += 24
    o.append("</g>")
    o.append('<rect x=".5" y=".5" width="%d" height="%d" rx="12" fill="none" stroke="#000" stroke-opacity=".18"/>' % (W - 1, H - 1))
    write("hero-app.svg", svg(W, H, "\n".join(o),
                              "Gantlett's window: a ledger migration plan with linked tasks, resource badges, markers, "
                              "the critical path, a utilisation band, and the inspector open on the selected task"))


def main():
    os.makedirs(OUT, exist_ok=True)
    hero()
    for key in THEMES:
        page = Page(key, THEME_PLAN, days=17, day_w=19, row_h=25, today=9.5, fs=9.5, uid="t-" + key,
                    color_by_phase=True)
        write("theme-%s.svg" % key, page_svg(page, "The same plan drawn in the %s theme" % THEMES[key]["name"], radius=0))
    cartoon = Page("presentation", CARTOON_PLAN, days=23, day_w=22, row_h=44, fs=14, header=True, uid="cartoon",
                   color_by_phase=True, today=12)
    write("spectrum-cartoon.svg", page_svg(cartoon, "A presentation-style sketch of a plan: four broad phases and a callout"))
    formal = Page("classic", FORMAL_PLAN, days=33, day_w=17, row_h=24, fs=9.5, today=16.5, uid="formal", legend=True)
    write("spectrum-formal.svg", page_svg(formal, "A working plan: linked tasks, resources, markers, and the critical path"))
    lanes = Page("classic", LANES_PLAN, days=27, day_w=22, row_h=34, fs=11.5, today=9.5, uid="lanes", pad_rows=0.1)
    write("swimlanes.svg", page_svg(lanes, "Three teams' work in swimlanes, with a repeating meeting and deadlines"))
    for name, plan in (("before", LEVEL_BEFORE), ("after", LEVEL_AFTER)):
        page = Page("classic", plan, days=15, day_w=22, row_h=30, util=True, fs=10.5, uid="lv-" + name, pad_rows=0.1)
        write("level-%s.svg" % name, page_svg(page, "Resource utilisation %s levelling" % name))


if __name__ == "__main__":
    main()
