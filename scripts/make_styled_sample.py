#!/usr/bin/env python3
"""make_styled_sample.py - writes a .habad document with fonts and styles (docs/habad_format.md) for the
README screenshots: python3 scripts/make_styled_sample.py garden.habad"""
import struct
import sys
import zlib

SERIF = "fDejaVu Serif"
MONTHS = [
    ("March", "Waking the beds",
     "Wait until a handful of soil *crumbles* instead of sticking together. Working wet ground squeezes the air out of it, "
     "and it takes a _whole summer_ to recover.",
     ["Sow broad beans, spinach and radishes", "Plant early potatoes", "Divide large clumps of perennials"]),
    ("April", "Sun, hail and patience",
     "One warm week does not make a spring. Tomatoes stay inside, but they can visit the garden on *mild afternoons* to get "
     "used to wind and light.",
     ["Sow carrots and cover them with fleece", "Put up supports for the peas", "Check the evening forecast for frost"]),
    ("May", "Everything at once",
     "After the last frost the tender plants move out. Plant tomatoes *deeper* than they stood in the pot: the buried stem "
     "grows roots of its own.",
     ["Plant out tomatoes and courgettes", "Sow a second row of beans", "Earth up the potatoes"]),
    ("June", "Strawberries",
     "Put straw under the strawberries before the fruit touches the soil. Pick them in the morning, and eat the ones with a "
     "_slug hole_ first.",
     ["Stop harvesting asparagus", "Net the currants before the birds find them", "Sow biennials for next year"]),
]


def chapter(year, month, title, text, tasks):
    """(text, style) pieces; *bold* and _underlined_ in the running text."""
    yield f"{month} {year}\n", "bs16" + SERIF
    yield title + "\n\n", "i" + SERIF
    style, piece = "", ""
    for c in text:
        if c not in "*_":
            piece += c
            continue
        yield piece, style
        piece, style = "", "" if style else ("b" if c == "*" else "u")
    yield piece + "\n\n", style
    yield f"To do in {month}\n", "b"
    yield "".join(f"- {t}\n" for t in tasks) + "\n\n", ""


def page(pieces):
    text, runs = b"", []
    for piece, style in pieces:
        data = piece.encode()
        if not data:
            continue
        text += data
        runs.append(f"{len(data)}:{style}" if style else str(len(data)))
    return text, ";".join(runs).encode()


def main():
    pages = [page([("The Garden Year\n", "bs28" + SERIF), ("Notes for a temperate northern garden\n\n", "is12" + SERIF),
                   *chapter(2017, *MONTHS[0]), *chapter(2017, *MONTHS[1])])]
    for i in range(2, 40, 2):
        pages.append(page([*chapter(2017 + i // 4, *MONTHS[i % 4]), *chapter(2017 + i // 4, *MONTHS[i % 4 + 1])]))
    header = struct.pack("<8sHHIIQ", b"\x89HABAD\r\n", 2, 0, 1, len(pages), sum(len(t) for t, _ in pages))
    with open(sys.argv[1], "wb") as f:
        f.write(header + struct.pack("<I", zlib.crc32(header)))
        for parts in pages:
            for part in parts:
                f.write(struct.pack("<II", len(part), zlib.crc32(part)) + part)


if __name__ == "__main__":
    if len(sys.argv) != 2:
        sys.exit(__doc__)
    main()
