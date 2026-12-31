# Every kind of border Excel has, written with openpyxl.
import sys
from openpyxl import Workbook
from openpyxl.styles import Border, Side, Color
kinds = ["thin", "hair", "dotted", "dashed", "dashDot", "dashDotDot", "double", "medium", "mediumDashed", "mediumDashDot", "mediumDashDotDot", "slantDashDot", "thick"]
wb = Workbook(); ws = wb.active; ws.title = "Lines"
for i, k in enumerate(kinds):
    c = ws.cell(row=2 + 2 * i, column=2, value=k)
    c.border = Border(top=Side(k, color="FFB3261E"), bottom=Side(k, color=Color(indexed=64)), left=Side(k, color=Color(theme=1)), right=Side(k, color=Color(theme=4)))
ws["D2"].border = Border(diagonal=Side("dashed", color="FF1F5FC4"), diagonalDown=True)
ws["D4"].border = Border(diagonal=Side("thick"), diagonalUp=True, diagonalDown=True)
ws["D6"].border = Border(diagonal=Side("thin"))  # no direction, so nothing shows
wb.save(sys.argv[1])
