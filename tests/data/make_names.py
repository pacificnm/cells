# Makes names.xlsx: sheets that start with a row of names, and some that only look like it. Needs openpyxl.
import datetime
import os
from openpyxl import Workbook
from openpyxl.styles import Font

wb = Workbook()
def sheet(name, rows, bold=0):
    s = wb.create_sheet(name)
    for r in rows: s.append(r)
    if bold:
        for c in s[bold]: c.font = Font(bold=True)
    return s

wb.remove(wb.active)
s = sheet("Bills", [["Payee", "Amount", "Next\nDue", "Twice"], ["GitHub", 7.28, datetime.date(2026, 12, 23), "=B2*2"], ["Rent", 900, datetime.date(2027, 1, 1), "=B3*2"], ["Water", 41.5, datetime.date(2027, 1, 9), "=B4*2", "late"]], 1)
s.freeze_panes = "B2"
s = sheet("Summary", [["Total", "=SUM(Bills!B:B)"], ["Rent", '=VLOOKUP("Rent",Bills!$A$1:$B$4,2,FALSE)'], ["Largest", "=MAX(Bills!B2:B4)"], ["Rows", "=COUNTA(Counted!A:A)-1"], ["Name", "=Named!A1"]])
sheet("Counted", [["Item", "Price"], ["Pen", 1], ["Cup", 4]], 1)
sheet("Named", [["Item", "Price"], ["Pen", 1], ["Cup", 4]], 1)
sheet("Words", [["Ann", "Boston"], ["Bo", "Austin"], ["Cy", "Dallas"]])
s = sheet("Years", [["Region", 2025, 2026], ["North", 1, 2], ["South", 3, 4]])
s.auto_filter.ref = "A1:C3"
sheet("Report", [["Budget 2026"], [], ["Item", "Price"], ["Pen", 1], ["Cup", 4]], 1)
sheet("Lower", [[], [], ["Item", "Price"], ["Pen", 1], ["Cup", "=B4*2"]], 3)
sheet("Numbers", [[1, 2], [3, 4]])
wb.save(os.path.join(os.path.dirname(os.path.abspath(__file__)), "names.xlsx"))
