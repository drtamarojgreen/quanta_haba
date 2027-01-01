# Editing large documents: the context editor compared

How the [context editor](context_editor.md) handles 1, 10 and 50 MB text documents (about 290, 2900 and 14,600 pages) compared
with three other editors:

- **LibreOffice Writer**, for OpenOffice. It is the maintained successor of OpenOffice.org. Apache OpenOffice itself was not
  available on the test machine, so nothing here was measured with it.
- **GNOME Text Editor** and **GNU Emacs**, because "GNU text editor" can mean either.

## Summary

**Where the context editor is ahead**
- **Opening:** the first page is on screen in 0.13 s at every size, against 0.4–0.8 s (Emacs), 2.2 s (GNOME) and 4–6 s (Writer).
- **Typing:** about 5 ms from key to screen on the first and last page at every size. GNOME Text Editor and Emacs are close
  in the median but have slower outliers (15–130 ms). Writer is as fast on small documents; at 50 MB it took 100 ms and then stopped
  reacting.
- **Memory:** the editor stays at about 34 MB at every size. TissDB keeps the pages in a file and also in its own memory, so it grows
  with the document: 16 MB at 10 MB, 62 MB at 50 MB. Together that is 48 and 96 MB, against 116 to 406 MB and 154 to 696 MB for the others.
- **Spelling:** misspellings are marked on whatever page you look at, at every size. Writer and, for small files, GNOME Text
  Editor check the whole document first.

**Where it is behind**
- **Saving is the slowest or second slowest** (0.8 s for 10 MB, 3.3 s for 50 MB): every page is fetched from TissDB.
- **Replace All is much slower than in Emacs** (2.1 s against 0.6 s at 10 MB, 9.4 s against 1.2 s at 50 MB), for the same reason. It is
  faster than Writer and GNOME Text Editor.
- **Emacs is ready sooner at 50 MB** (1.3 s against 2.7 s): the context editor shows the first page at once, but you can only edit after
  all pages are stored.
- **It knows fonts, sizes, bold, italics and underline, but nothing beyond that** (added after these measurements). Writer is a word processor; it lays out real pages with fonts, styles, images and tables, and
  that is what its time and memory go into.

The context editor was measured with a TissDB that has the [bug fixes](tissdb_patch.md) applied.

## Results

Measured 2027-01-01 on Intel(R) Xeon(R) Processor @ 2.60GHz (16 hardware threads), Linux-6.18.44-fc-v5701-x86_64-with-glibc2.39, Xvfb 1320×840. Medians of 3 runs (one for documents over 20 MB), lower is better. An editor was stopped when one step took longer than 300 s. "Not measured": the editor was still checking the document 600 s after its start.

### 1 MB (4,968 lines, 687 matches replaced)

| | Haba context editor | LibreOffice Writer 26.2.5.2 | GNOME Text Editor 46.3 | GNU Emacs 30.2 |
|---|---:|---:|---:|---:|
| Start until the first text is on screen | 121 ms | 4.4 s | 2.2 s | 431 ms |
| Start until the document is loaded and the program idle | 179 ms | 9.1 s | 24.2 s | 936 ms |
| Typing on page 1: key to screen, median (95%) | 5 ms (5 ms) | 3 ms (15 ms) | 6 ms (131 ms) | 6 ms (56 ms) |
| Jump to the end | 15 ms | 22 ms | 25 ms | 198 ms |
| Typing at the end: key to screen, median (95%) | 4 ms (5 ms) | 3 ms (14 ms) | 6 ms (26 ms) | 6 ms (33 ms) |
| Find a phrase near the end | 15 ms | 376 ms | 25 ms | 149 ms |
| Replace all | 394 ms | 851 ms | 7.1 s | 179 ms |
| Save | 277 ms | 361 ms | 107 ms | 189 ms |
| Memory after loading | 36 MB (editor 32 + TissDB 4) | 266 MB | 248 MB | 108 MB |
| Memory after replace all | 35 MB (editor 30 + TissDB 6) | 273 MB | 258 MB | 108 MB |

### 10 MB (49,606 lines, 6,694 matches replaced)

| | Haba context editor | LibreOffice Writer 26.2.5.2 | GNOME Text Editor 46.3 | GNU Emacs 30.2 |
|---|---:|---:|---:|---:|
| Start until the first text is on screen | 120 ms | 4.8 s | 2.3 s | 535 ms |
| Start until the document is loaded and the program idle | 643 ms | 54.1 s | 13.1 s | 1.0 s |
| Typing on page 1: key to screen, median (95%) | 5 ms (6 ms) | 8 ms (27 ms) | 7 ms (28 ms) | 7 ms (62 ms) |
| Jump to the end | 15 ms | 23 ms | 25 ms | 581 ms |
| Typing at the end: key to screen, median (95%) | 4 ms (5 ms) | 4 ms (22 ms) | 6 ms (24 ms) | 7 ms (33 ms) |
| Find a phrase near the end | 15 ms | 548 ms | 15 ms | 148 ms |
| Replace all | 2.1 s | 11.2 s | 4.5 s | 616 ms |
| Save | 847 ms | 497 ms | 450 ms | 211 ms |
| Memory after loading | 48 MB (editor 33 + TissDB 16) | 406 MB | 263 MB | 116 MB |
| Memory after replace all | 51 MB (editor 30 + TissDB 21) | 430 MB | 298 MB | 118 MB |

### 50 MB (247,916 lines, 33,854 matches replaced)

| | Haba context editor | LibreOffice Writer 26.2.5.2 | GNOME Text Editor 46.3 | GNU Emacs 30.2 |
|---|---:|---:|---:|---:|
| Start until the first text is on screen | 130 ms | 6.4 s | 2.2 s | 796 ms |
| Start until the document is loaded and the program idle | 2.7 s | > 600 s | 55.5 s | 1.3 s |
| Typing on page 1: key to screen, median (95%) | 4 ms (5 ms) | 100 ms (150 ms) | 6 ms (25 ms) | 7 ms (58 ms) |
| Jump to the end | 15 ms | 110 ms | 26 ms | 885 ms |
| Typing at the end: key to screen, median (95%) | 4 ms (4 ms) | no reaction in 20 s | 6 ms (15 ms) | 7 ms (36 ms) |
| Find a phrase near the end | 15 ms | not measured | 14 ms | 148 ms |
| Replace all | 9.4 s | not measured | 21.6 s | 1.2 s |
| Save | 3.3 s | not measured | 2.0 s | 281 ms |
| Memory after loading | 96 MB (editor 35 + TissDB 62) | 696 MB | 342 MB | 154 MB |
| Memory after replace all | 103 MB (editor 34 + TissDB 69) | not measured | 463 MB | 163 MB |

## Editing a thousand pages

The tables above measure typing at the start and the end. Here the edits are made in the middle of a document that LibreOffice Writer lays out as 999
pages; the context editor divides it into about 1,140. Emacs did not take part.

Measured 2027-01-01 on Intel(R) Xeon(R) Processor @ 2.60GHz (16 hardware threads), Xvfb 1320×840. Medians of 5 runs, lower is better. The document: 3.9 MB of text, 628,278 words, 2,716 matches replaced.

| | Haba context editor | LibreOffice Writer 26.2.5.2 | GNOME Text Editor 46.3 |
|---|---:|---:|---:|
| Open: first text on screen | 130 ms | 4.5 s | 2.1 s |
| Open: loaded and idle | 314 ms | 20.7 s | 6.1 s |
| Type in the middle: key to screen, median (95%) | 5 ms (6 ms) | 4 ms (18 ms) | 6 ms (23 ms) |
| Start a new line | 17 ms | 362 ms | 31 ms |
| Paste a page of text | 15 ms | 1.1 s | 25 ms |
| Undo the paste | 18 ms | 443 ms | 220 ms |
| Replace a word everywhere | 917 ms | 4.5 s | 1.5 s |
| Undo the replacement | 1.1 s | 8.3 s | 4.0 s |
| Save | 447 ms | 497 ms | 160 ms |
| Memory after opening | 40 MB | 313 MB | 242 MB |
| Memory after all edits | 39 MB | 362 MB | 445 MB |

- **Same text, same keys** in every editor: find a phrase in the middle, type 40 characters, press Enter, paste 3,300 characters from the clipboard, undo, paste again,
  replace "garden" by "greenhouse" everywhere, save, undo the replacement, save. Replacing and saving in Writer go through its API, as above.
- **The files were checked** after both saves, in every run: what was typed is there, the page is there once, and all matches are replaced, or all are back.
- **Times count until the program has finished reacting,** that is until neither its processes nor its window did anything for 0.3 s. Writer may show a new line or a pasted page
  before that, and then still arrange the pages that follow.
- **Opening:** "loaded and idle" includes Writer's spell check of the whole document. You can type before it ends.
- **Spelling** was on in all three. GNOME Text Editor marked no misspellings in this document, as in the 10 MB one.
- **Memory** of the context editor includes TissDB.

`bench/compare_edits.py` repeats it; the raw figures, with the lowest and highest of the 5 runs, are in [`bench/results/edits.json`](../bench/results/edits.json).

## How to read the numbers

- **Spelling was on in every editor**, but does not mean the same everywhere:

  | | What is checked |
  |---|---|
  | Context editor | The current page and its nearest neighbours. |
  | Writer | The whole document, in the background. |
  | GNOME Text Editor | The whole document at 1 MB, which is why that takes longer than 10 MB to become idle. In the 10 MB file it marked nothing: it seems to switch spelling off for large files. Spelling is off by default and was turned on for the test. |
  | Emacs | `flyspell-mode`: only words you type or move over. Text that is already there is not marked. |

- **Typing:** 40 single keys, each measured from the key event to the last repaint it causes. In brackets: 95% of the keys were
  faster.
- **Find:** from Enter (Emacs: the last letter, it searches while you type) until the match is on screen. The phrase is
  at 95% of the document and the caret at its start.
- **Writer's find, replace all and save** were called through its API and leave out its dialogs.
- **Replace all** replaced "garden" by "greenhouse". The file each editor then saved was checked: all matches replaced, none lost.
- **Save:** the context editor waits until the file is safely on disk (`fsync`) before it replaces the old one.
- **An action counts as finished** when neither the processes nor the window did anything for 0.3 s (loading: 1.5 s).
  Times under about 20 ms are at the limit of this method.
- **Memory** is the proportional memory (PSS) of all processes of the editor; for the context editor this includes TissDB. Files the operating system keeps cached are not counted for any editor.
- **The display is virtual** and without graphics hardware. GTK programs (GNOME Text Editor, Writer) start faster on a real
  desktop.
- Everything was measured on Linux. The Windows editor was only run under Wine, where timings mean little.
- The 50 MB documents were measured once. The documents are generated English prose, one line per paragraph.

## Features for large documents

| | Context editor | Writer | GNOME Text Editor | Emacs |
|---|---|---|---|---|
| Text in the editor's memory | 3 pages | all | all | all |
| Overview of the pages | Graph: near pages larger | Page thumbnails in a separate view | – | – |
| Find marks the pages with matches | yes | – | – | – |
| Undo of Replace All in one step | yes | yes | yes | yes |
| Regular expressions | – | yes | yes | yes |
| Unsaved edits after a crash | restored, at most half a second is lost | restored, saved at intervals | drafts are restored | restored, saved at intervals |
| Fonts, sizes, bold, italics, underline | yes, in `.habad` files | yes | – | – (Org mode and others) |
| Images, tables, page layout | – | yes | – | – (Org mode and others) |

The table lists what the programs offer; except for the context editor's column it was not tested here.

## Repeating it

See [`bench/README.md`](../bench/README.md#large-documents-context-editor-vs-other-editors). The raw medians are in
[`bench/results/text_editors.json`](../bench/results/text_editors.json).
