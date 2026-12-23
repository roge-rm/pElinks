#!/usr/bin/env python3
"""Writes ce/japanese_table.inc, the Unicode values of the Shift_JIS and EUC-JP characters.

  python3 ce/japanese_table.py

They come from Python's cp932 codec, in rows of 94 as in JIS X 0208. Rows without
characters are left out, so japanese_rows says where each row is, 0 for none.
Rows 95 to 114 are for private use and are worked out in the code."""
from pathlib import Path

ROWS = 120


def character(row, cell):
    lead = row // 2 + (0x81 if row < 62 else 0xC1)
    trail = cell + 0x9F if row & 1 else cell + (0x40 if cell < 63 else 0x41)
    try:
        return ord(bytes((lead, trail)).decode("cp932"))
    except UnicodeDecodeError:
        return 0


def lines(values, width, form):
    for start in range(0, len(values), width):
        yield "\t" + ", ".join(form % value for value in values[start:start + width]) + ","


rows, table = [], []
for row in range(ROWS):
    values = [character(row, cell) for cell in range(94)]
    if 94 <= row < 114 or not any(values):
        rows.append(0)
    else:
        table += values
        rows.append(len(table) // 94)
out = ["/* Made by ce/japanese_table.py. */", "",
       f"static const unsigned char japanese_rows[{ROWS}] = {{", *lines(rows, 16, "%d"), "};", "",
       f"static const unsigned short japanese_table[{len(table)}] = {{", *lines(table, 12, "0x%04x"), "};"]
Path(__file__).with_name("japanese_table.inc").write_text("\n".join(out) + "\n")
print(len(rows) + 2 * len(table), "bytes of tables")
