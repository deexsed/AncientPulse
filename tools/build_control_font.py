"""Build the editable Qt control font from the shared TFT glyph masks."""

import ast
import re
from pathlib import Path

from fontTools.fontBuilder import FontBuilder
from fontTools.pens.ttGlyphPen import TTGlyphPen


ROOT = Path(__file__).resolve().parents[1]

# Additional punctuation for editable Qt controls.
EXTRA = {
    '"': (10, 10, 0, 0, 0, 0, 0), "#": (10, 10, 31, 10, 31, 10, 10),
    "$": (4, 15, 20, 14, 5, 30, 4), "&": (12, 18, 20, 8, 21, 18, 13),
    "*": (0, 4, 21, 14, 21, 4, 0), ";": (0, 0, 12, 12, 0, 12, 8),
    "<": (1, 2, 4, 8, 4, 2, 1), "=": (0, 0, 31, 0, 31, 0, 0),
    ">": (16, 8, 4, 2, 4, 8, 16), "@": (14, 17, 23, 21, 23, 16, 14),
    "[": (14, 8, 8, 8, 8, 8, 14), "\\": (16, 16, 8, 4, 2, 1, 1),
    "]": (14, 2, 2, 2, 2, 2, 14), "^": (4, 10, 17, 0, 0, 0, 0),
    "_": (0, 0, 0, 0, 0, 0, 31), "`": (8, 4, 0, 0, 0, 0, 0),
    "{": (6, 8, 8, 16, 8, 8, 6), "|": (4, 4, 4, 4, 4, 4, 4),
    "}": (12, 2, 2, 1, 2, 2, 12), "~": (0, 0, 9, 22, 0, 0, 0),
    "·": (0, 0, 0, 4, 0, 0, 0), "•": (0, 0, 14, 14, 14, 0, 0),
    "…": (0, 0, 0, 0, 0, 0, 21), "⌄": (0, 0, 17, 10, 4, 0, 0),
}


def shape(rows):
    pen = TTGlyphPen(None)
    for row, bits in enumerate(rows):
        y = (6 - row) * 100
        for column in range(5):
            if bits & (16 >> column):
                x = column * 100
                pen.moveTo((x, y))
                pen.lineTo((x, y + 100))
                pen.lineTo((x + 100, y + 100))
                pen.lineTo((x + 100, y))
                pen.closePath()
    return pen.glyph()


def main():
    source = (ROOT / "protocol/display_glyphs.c").read_text(encoding="utf-8")
    masks = {
        ast.literal_eval(char): tuple(map(int, rows.split(",")))
        for char, rows in re.findall(r"\[('(?:\\.|[^'\\])')-32\]=\{([0-9,]+)\}", source)
    }
    lowercase = (ROOT / "desktop/src/lowercase_glyphs.h").read_text(encoding="utf-8")
    masks.update({
        char: tuple(map(int, rows.split(",")))
        for char, rows in re.findall(r"/\* ([a-z]) \*/ \{([0-9, ]+)\}", lowercase)
    })
    masks.update(EXTRA)
    masks[" "] = (0,) * 7
    assert all(chr(code) in masks for code in range(32, 127))

    cmap = {ord(char): f"uni{ord(char):04X}" for char in masks}
    glyphs = {".notdef": shape(masks["?"])}
    glyphs.update({cmap[ord(char)]: shape(rows) for char, rows in masks.items()})
    for char, target in {"—": "-", "–": "-", "−": "-", "’": "'", "×": "X", "\u00a0": " "}.items():
        cmap[ord(char)] = cmap[ord(target)]

    family = "GSIstat Controls"
    font = FontBuilder(1000, isTTF=True)
    font.setupGlyphOrder(list(glyphs))
    font.setupCharacterMap(cmap)
    font.setupGlyf(glyphs)
    for glyph in glyphs.values():
        glyph.recalcBounds(glyphs)
    font.setupHorizontalMetrics({name: (600, glyph.xMin) for name, glyph in glyphs.items()})
    font.setupHorizontalHeader(ascent=800, descent=-100)
    font.setupNameTable({"familyName": family, "styleName": "Regular",
                         "uniqueFontIdentifier": family + " 1.0", "fullName": family,
                         "psName": "GSIstatControls", "version": "Version 1.0"})
    font.setupOS2(sTypoAscender=800, sTypoDescender=-100, usWinAscent=800, usWinDescent=100)
    font.setupPost(isFixedPitch=1)
    font.font.recalcTimestamp = False
    font.font["head"].created = font.font["head"].modified = 3760000000
    font.save(ROOT / "desktop/assets/gsistat-controls.ttf")


if __name__ == "__main__":
    main()
