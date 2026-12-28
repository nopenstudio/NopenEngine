"""Bake the supplied icon sheet into tintable distance fields (requires Pillow)."""

from pathlib import Path
from math import sqrt

from PIL import Image, ImageOps


ROOT = Path(__file__).resolve().parent
CELL = 40
RANGE = 8
# The sheet is an 8 × 9 grid. Each entry is (column, row).
ICONS = {
    "HOME": (0, 0), "DOCUMENT": (2, 0), "PHOTO": (3, 0),
    "MUSIC": (4, 0), "VIDEO": (5, 0), "DOWNLOAD": (6, 0),
    "SETTINGS": (2, 1), "BELL": (3, 1), "POWER": (4, 1),
    "LOCK": (5, 1), "SHIELD": (7, 1), "TERMINAL": (0, 2),
    "SYNC": (1, 2), "PLUS": (0, 3), "CHECK": (4, 3),
    "GRID": (2, 4), "ORBIT": (3, 4), "DISPLAY": (6, 4),
    "BATTERY": (0, 5), "VOLUME": (6, 5), "FOCUS": (7, 6),
    "WIFI": (4, 7), "CHIP": (6, 8), "PULSE": (7, 8),
}


def field(sheet, col, row):
    # The supplied sheet has slightly irregular spacing between rows.
    columns = (20, 114, 206, 300, 394, 485, 577, 671, 760)
    rows = (23, 110, 196, 282, 360, 450, 525, 598, 672, 751)
    scale = sheet.width / 780
    cell = sheet.crop(tuple(round(v * scale) for v in
                            (columns[col], rows[row], columns[col + 1], rows[row + 1])))
    bounds = cell.point(lambda v: 255 if v >= 150 else 0).getbbox()
    if bounds is None:
        raise ValueError(f"Empty icon at column {col}, row {row}")

    oversample = 3
    side = CELL * oversample
    glyph = cell.crop(bounds)
    ratio = 33 * oversample / max(glyph.size)
    glyph = glyph.resize(tuple(round(v * ratio) for v in glyph.size), Image.Resampling.LANCZOS)
    mask = Image.new("L", (side, side))
    mask.paste(glyph, ((side - glyph.width) // 2, (side - glyph.height) // 2))
    pixels = mask.load()
    edges = []
    for y in range(side - 1):
        for x in range(side - 1):
            inside = pixels[x, y] >= 150
            if inside != (pixels[x + 1, y] >= 150):
                edges.append((x + .5, y))
            if inside != (pixels[x, y + 1] >= 150):
                edges.append((x, y + .5))

    values = []
    for y in range(CELL):
        for x in range(CELL):
            px, py = x * oversample + 1, y * oversample + 1
            dist = sqrt(min((px - ex) ** 2 + (py - ey) ** 2 for ex, ey in edges)) / oversample
            signed = dist if pixels[px, py] >= 150 else -dist
            values.append(max(0, min(255, round(255 * (.5 + signed / RANGE)))))
    return values


def main():
    with Image.open(ROOT / "crimson-icons.png") as image:
        sheet = ImageOps.grayscale(image)
    output = ROOT.parents[1] / "examples/preview/crimson_icons.inc"
    with output.open("w", encoding="ascii") as out:
        out.write("/* Generated from ui/assets/crimson-icons.png by bake_crimson_icons.py. */\n")
        for name, (column, row) in ICONS.items():
            out.write(f"    {{NUI_ICON_{name},\n")
            values = field(sheet, column, row)
            for start in range(0, len(values), CELL):
                octets = "".join(f"\\{byte:03o}" for byte in values[start:start + CELL])
                out.write(f'        "{octets}"\n')
            out.write("    },\n")


if __name__ == "__main__":
    main()
