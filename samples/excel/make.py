#!/usr/bin/env python3
"""Writes the workbooks both platforms' tests read. Standard library only.

    python3 samples/excel/make.py

plan-libreoffice.xlsx is plan.xlsx opened and saved by LibreOffice, so that a
real spreadsheet's own writing is read too:

    soffice --headless --convert-to xlsx --outdir <folder> samples/excel/plan.xlsx
"""
import datetime, os, zipfile
from xml.sax.saxutils import escape

HERE = os.path.dirname(os.path.abspath(__file__))
MAIN = "http://schemas.openxmlformats.org/spreadsheetml/2006/main"
OFFICE = "http://schemas.openxmlformats.org/officeDocument/2006/relationships"
HEAD = '<?xml version="1.0" encoding="UTF-8" standalone="yes"?>\n'
# Cell styles, by their place in styles.xml.
DATE, PERCENT, CUSTOM = 1, 2, 3


def serial(day, is1904=False):
    epoch = datetime.date(1904, 1, 1) if is1904 else datetime.date(1899, 12, 30)
    return (datetime.date.fromisoformat(day) - epoch).days


class Date(str):
    """A day held as a real date."""


class Formula:
    def __init__(self, text, value):
        self.text, self.value = text, value


class Workbook:
    def __init__(self, is1904=False):
        self.strings, self.sheets, self.is1904 = [], [], is1904

    def string(self, text):
        if text not in self.strings:
            self.strings.append(text)
        return self.strings.index(text)

    def cell(self, place, value):
        if value is None:
            return ""
        if isinstance(value, Formula):
            inner = self.cell(place, value.value) or f'<c r="{place}"></c>'
            return inner.replace(">", f"><f>{escape(value.text)}</f>", 1)
        if isinstance(value, Date):
            return f'<c r="{place}" s="{DATE}"><v>{serial(value, self.is1904)}</v></c>'
        if isinstance(value, tuple):
            return f'<c r="{place}" s="{value[1]}"><v>{value[0]}</v></c>'
        if isinstance(value, (int, float)):
            return f'<c r="{place}"><v>{value}</v></c>'
        return f'<c r="{place}" t="s"><v>{self.string(value)}</v></c>'

    def add(self, name, rows, merges=(), hidden=False):
        """`rows` is a list of (outline level, cells), a None row being blank."""
        out = []
        for number, row in enumerate(rows, 1):
            if row is None:
                continue
            level, cells = row
            body = "".join(self.cell(f"{chr(65 + i)}{number}", v) for i, v in enumerate(cells))
            out.append(f'<row r="{number}"' + (f' outlineLevel="{level}"' if level else "") + f">{body}</row>")
        merged = "".join(f'<mergeCell ref="{m}"/>' for m in merges)
        self.sheets.append((name, hidden, f'{HEAD}<worksheet xmlns="{MAIN}"><sheetData>{"".join(out)}</sheetData>'
                            + (f'<mergeCells count="{len(merges)}">{merged}</mergeCells>' if merges else "") + "</worksheet>"))

    def save(self, name):
        kinds = "application/vnd.openxmlformats-officedocument.spreadsheetml."
        sheets = "".join(f'<sheet name="{escape(n)}" sheetId="{i}"' + (' state="hidden"' if h else "") + f' r:id="rId{i}"/>'
                         for i, (n, h, _) in enumerate(self.sheets, 1))
        links = "".join(f'<Relationship Id="rId{i}" Type="{OFFICE}/worksheet" Target="worksheets/sheet{i}.xml"/>'
                        for i in range(1, len(self.sheets) + 1))
        # "Research" as Excel writes text in two styles, with a reading aid.
        strings = "".join('<si><r><t>Re</t></r><r><rPr><b/></rPr><t>search</t></r><rPh sb="0" eb="2"><t>READING</t></rPh></si>'
                          if s == "Research" else f'<si><t xml:space="preserve">{escape(s)}</t></si>' for s in self.strings)
        files = {
            "[Content_Types].xml": '<Types xmlns="http://schemas.openxmlformats.org/package/2006/content-types">'
                '<Default Extension="rels" ContentType="application/vnd.openxmlformats-package.relationships+xml"/>'
                '<Default Extension="xml" ContentType="application/xml"/>'
                f'<Override PartName="/xl/workbook.xml" ContentType="{kinds}sheet.main+xml"/>'
                f'<Override PartName="/xl/styles.xml" ContentType="{kinds}styles+xml"/>'
                f'<Override PartName="/xl/sharedStrings.xml" ContentType="{kinds}sharedStrings+xml"/>'
                + "".join(f'<Override PartName="/xl/worksheets/sheet{i}.xml" ContentType="{kinds}worksheet+xml"/>'
                          for i in range(1, len(self.sheets) + 1)) + "</Types>",
            "_rels/.rels": '<Relationships xmlns="http://schemas.openxmlformats.org/package/2006/relationships">'
                f'<Relationship Id="rId1" Type="{OFFICE}/officeDocument" Target="xl/workbook.xml"/></Relationships>',
            "xl/workbook.xml": f'<workbook xmlns="{MAIN}" xmlns:r="{OFFICE}">'
                + ('<workbookPr date1904="1"/>' if self.is1904 else "") 
                # The last sheet in front, or LibreOffice shows a hidden first one.
                + f'<bookViews><workbookView activeTab="{len(self.sheets) - 1}"/></bookViews><sheets>{sheets}</sheets></workbook>',
            "xl/_rels/workbook.xml.rels": '<Relationships xmlns="http://schemas.openxmlformats.org/package/2006/relationships">' + links
                + f'<Relationship Id="rId90" Type="{OFFICE}/styles" Target="styles.xml"/>'
                  f'<Relationship Id="rId91" Type="{OFFICE}/sharedStrings" Target="/xl/sharedStrings.xml"/>'
                  # Never opened.
                  f'<Relationship Id="rId92" Type="{OFFICE}/externalLink" Target="https://example.com/other.xlsx" TargetMode="External"/>'
                  "</Relationships>",
            "xl/styles.xml": f'<styleSheet xmlns="{MAIN}"><numFmts count="1"><numFmt numFmtId="164" formatCode="[$-409]ddd\\ d\\-mmm&quot; of &quot;yyyy;@"/></numFmts>'
                '<fonts count="1"><font><sz val="11"/><name val="Calibri"/></font></fonts>'
                '<fills count="1"><fill><patternFill patternType="none"/></fill></fills>'
                '<borders count="1"><border/></borders><cellStyleXfs count="1"><xf numFmtId="0"/></cellStyleXfs>'
                '<cellXfs count="4"><xf numFmtId="0"/><xf numFmtId="14" applyNumberFormat="1"/><xf numFmtId="9" applyNumberFormat="1"/>'
                '<xf numFmtId="164" applyNumberFormat="1"/></cellXfs></styleSheet>',
            "xl/sharedStrings.xml": f'<sst xmlns="{MAIN}">{strings}</sst>',
        }
        for i, (_, _, xml) in enumerate(self.sheets, 1):
            files[f"xl/worksheets/sheet{i}.xml"] = xml
        with zipfile.ZipFile(os.path.join(HERE, name), "w") as archive:
            for path, text in files.items():
                entry = zipfile.ZipInfo(path, (1980, 1, 1, 0, 0, 0))
                entry.compress_type = zipfile.ZIP_DEFLATED
                archive.writestr(entry, text if text.startswith("<?xml") else HEAD + text)


HEADER = ["ID", "Task", "Owner", "Start", "Due Date", "Duration", "% Complete", "Predecessors", "Notes", "Cost"]


def plan(name, rows, is1904=False, merges=()):
    book = Workbook(is1904)
    book.add("Old plan", [(0, ["Task", "Start"]), (0, ["Not this one", Date("2020-01-01")])], hidden=True)
    book.add("About", [(0, ["This workbook holds the plan."])])
    book.add("Plan", [(0, ["Website relaunch"]), None, (0, HEADER)] + rows, merges=["A1:E1", *merges])
    book.save(name)


FIRST = [
    (0, [1, "Design"]),
    (1, [2, "Research", "Alice", Date("2026-01-05"), Formula("D5+4", Date("2026-01-09")), None, (1, PERCENT), None, None, 500]),
    (1, [3, "Prototype", None, Date("2026-01-12"), (serial("2026-01-16"), CUSTOM), None, (0.5, PERCENT), 2, "Two rounds", 800]),
    (0, [4, "Build"]),
    (1, [5, "Implement", "Bob; Carol", Date("2026-01-19"), None, "2 weeks", 0, "3FS"]),
    (1, [6, "Write help", "Dan", Date("2026-01-26"), Date("2026-01-30"), None, 0, "5SS"]),
    (0, [7, "Launch", None, "2026-02-02", None, 0, None, 5]),
    (0, [None, "Total", None, None, None, None, None, None, None, Formula("SUM(J5:J6)", 1300)]),
]
# Renamed, moved, finished, dropped, and added since.
CHANGED = [
    (0, [1, "Design"]),
    (1, [2, "User research", "Alice", Date("2026-01-05"), Date("2026-01-09"), None, (1, PERCENT)]),
    (1, [3, "Prototype", None, Date("2026-01-12"), Date("2026-01-20"), None, (1, PERCENT), 2, "Two rounds"]),
    (0, [4, "Build"]),
    (1, [5, "Implement", "Bob", Date("2026-01-21"), Date("2026-02-06"), None, (0.25, PERCENT), "3FS"]),
    (1, [8, "Train support", "Erin", Date("2026-02-02"), Date("2026-02-06"), None, 0, "5SS"]),
    (0, [7, "Launch", None, Date("2026-02-09"), None, 0, None, "5; 8"]),
]

if __name__ == "__main__":
    plan("plan.xlsx", FIRST, merges=["C5:C6"])
    plan("plan-changed.xlsx", CHANGED, merges=["C5:C6"])
    plan("plan-1904.xlsx", [(0, [1, "Research", "Alice", Date("2026-01-05"), Date("2026-01-09")])], is1904=True)
    plan("formula-without-an-answer.xlsx", [(0, [1, "Research", "Alice", Date("2026-01-05"), Formula("D4+4", None)])])
