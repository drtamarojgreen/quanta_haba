# The .habad format

`.habad` is the binary form of the editor's text documents: large texts from the context editor, and presentations, which are otherwise saved
as `.haba`. (`.habab` is a different format, for 2D and 3D graphics.) The text is not changed, compressed or encrypted. Compared with a
text file, it keeps fonts and styles, damage is noticed when the file is opened, and the pages stay as they were.

All numbers are unsigned and little-endian. Checksums are CRC-32 as in zlib and PNG.

| Offset | Size | Header |
|---:|---:|---|
| 0 | 8 | `89 48 41 42 41 44 0D 0A` (`\x89HABAD\r\n`) |
| 8 | 2 | Version: 1, or 2 if the document has fonts or styles. Readers refuse any other. |
| 10 | 2 | 0. Readers ignore it. |
| 12 | 4 | Kind: 1 text, 2 presentation |
| 16 | 4 | Number of pages |
| 20 | 8 | Size of the text of all pages together, in bytes |
| 28 | 4 | Checksum of bytes 0 to 27 |

Then, for every page:

| Size | Page |
|---:|---|
| 4 | Size of its text in bytes, at most 16 MB |
| 4 | Checksum of the text |
| … | The text |

In version 2 every page goes on with its fonts and styles:

| Size | Fonts and styles of a page |
|---:|---|
| 4 | Size of the following in bytes |
| 4 | Its checksum |
| … | Runs of text separated by `;`, or nothing if the page has only the usual font |

A run is its length in bytes and, unless it is in the usual font, `:` and what is different: `b` bold, `i` italic, `u` underlined, `s` and the size in
points, `f` and the name of the font (always last). The lengths add up to the size of the text. For example, `12;5:b;7:bis14fDejaVu Serif` stands for 12 usual
bytes, 5 bold ones, and 7 that are bold, italic, 14 points and in DejaVu Serif.

The document is the text of all pages, joined without anything in between. The file ends after the last page.

The editor recognizes the format by its first bytes, so a renamed file opens too. Saving goes by the extension: `.habad` is written in this format,
everything else as text. The code is in `src/c/app/context/HabadFile.*`.
