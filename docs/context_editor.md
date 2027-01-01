# Context editor: large documents as a graph of pages

The context editor is a workspace of the C++ editor (Windows, Linux/BSD, macOS) for text of any size, with fonts and simple styles.
A document is split into pages of about one printed page. The pages are nodes of a graph in
[TissDB](https://github.com/drtamarojgreen/quanta_tissu), and only the page being edited and its nearest neighbours are
in the editor's memory, laid out and spell-checked. The cost of typing therefore does not depend on the size of the document.

How it compares with LibreOffice Writer, GNOME Text Editor and GNU Emacs:
[`large_document_comparison.md`](large_document_comparison.md).

```bash
haba-editor --context notes.txt      # or File ▸ Open in Context Editor… (Ctrl+Shift+O), View ▸ Context Editor
haba-editor --install-tissdb         # optional: install TissDB without being asked
```

![The context editor with a 10 MB document: the current sheet in the middle, the page graph on the right](images/editor_context.png)

## Parts

| File | Role |
|------|------|
| `src/c/app/context/PageStore.h` | The interface to the stored graph: nodes with text and `prev`/`next` edges. |
| `src/c/app/context/PageDocument.*` | The document: paging, the pages in memory, editing, undo, find and replace, loading and saving. No UI. |
| `src/c/app/context/RichText.*` | Text with fonts and styles. |
| `src/c/app/context/HabadFile.*` | Reading and writing [`.habad`](habad_format.md). |
| `src/c/app/tissdb/TissDbConnector.*` | The connector to TissDB: finds, installs, starts and talks to it. Not tied to the context editor. |
| `src/c/app/context/TissDbPages.*` | Keeps the page graph in TissDB through the connector. |
| `src/c/app/context/SpellChecker.*` | Spell checking: which words, the user's own words, a cache. `SpellHunspell.cpp` / `SpellWindows.cpp`: the checker of the system. |
| `src/c/app/tissdb/Os.h` | Locks, processes, atomic saving, connections; `OsPosix.cpp` and `OsWindows.cpp`. |
| `src/c/editor/native/ContextView.*` | The workspace: toolbar, find bar, status, background jobs. |
| `src/c/editor/native/PageEditor.cpp` | The sheets: layout, caret, typing, painting. |
| `src/c/editor/native/GraphPanel.cpp` | The page graph on the right. |
| `src/c/editor/native/TissDbDialog.cpp`, `src/c/editor/win32/TissDbDialog.cpp` | The question where to install TissDB from. |
| `src/c/editor/win32/ContextPanel.*` | The same view in the Win32 editor: the portable toolkit runs in a child window (`src/c/ui/platform/Win32Embedded.*`). |

## The page graph

Each document is one TissDB database, `haba_ctx_<time>_<random>`:

- Collection `pages`: one document per page, `p<id>` = `{prev, next, title, shape, text, format}`. `p1` is an empty sentinel whose
  `next` edge leads to the first page. `title` and `shape` (how full each row is) draw the preview of pages that are not in memory.
  `format` holds the [fonts and styles](#fonts-and-styles); it is empty for plain text.
- Collection `meta`: the source file, its size and time when it was read or saved, whether there are unsaved edits, and
  whether it is a presentation.

The only edges are the reading order. A page ends at a line end after 48 lines or about 3200 bytes; a line longer than
16 KB is divided between pages. The document is exactly the concatenation of its pages: line endings, invalid UTF-8 and
control characters survive. Pasted text and new lines get the line endings the document has.

**Memory.** For all pages the editor keeps an id, size, title and shape (about 200 bytes per page, 3 MB for 14,600 pages). Text is loaded for the
current page ±1 (`PageDocument::kNeighbours`); a page leaving that window is written to TissDB first if it was edited.

**Edits** inside a page stay in memory and are stored half a second after the last key. Anything that splits, joins or
deletes pages is copy-on-write: new pages are stored, then the edge of the page before them is moved, which is a single
write, and only then are the old pages deleted. An interruption at any point leaves the old or the new document. The tests
stop the store after every single write to check this.

**Find** asks TissDB for the pages that contain the text (`INSTR`) and loads only those. It does not use `LIKE`, which misses
text on all but one-line pages in a TissDB without the [patch](tissdb_patch.md). Case
is ignored for Latin, Greek and Cyrillic letters. A match never crosses the border of two pages; this matters only inside
lines over 16 KB.

**Saving** as `.habad` writes the [binary format](habad_format.md), with any other extension plain text. It streams the pages into a temporary file next to the target, syncs it and renames it over the target. The file is
not touched before that. Unsaved edits are found again when the same file is opened after a crash.

**Selecting a page** in the graph panel (click, wheel, keys or the bar) loads that page and its two neighbours from TissDB, and only
the ones that are not in memory yet. In a 50 MB document this took 0.7 ms (median of 1000 random pages, Linux). If TissDB does not
answer, the editor stays on its page and shows the error. What you type while the panel has the keyboard goes into the selected page.

## The connector

`TissDbConnector` (`src/c/app/tissdb`, CMake target `haba_tissdb`) can be used by any part of the editor:

```cpp
TissDbConnector db(TissDbOptions::fromEnvironment(configDirectory(), exeDirectory()));
if (!db.available()) db.installFromFolder("/path/to/quanta_tissu", log);   // or installFromRepository(log)
db.connect(log);                                   // starts or joins TissDB
db.createDatabase("notes");
db.createCollection("notes", "items");
db.put("notes", "items", {"n1", {{"text", "Water the plants"}, {"done", false}}});
if (auto doc = db.get("notes", "items", "n1")) use(doc->text("text"));
for (auto& d : db.query("notes", "SELECT _id FROM items WHERE done = ?", {false})) use(d.id);
```

There are also `insert` (many new documents in one request), `erase`, `databases` and `dropDatabase`. Errors are thrown as
`TissDbError`. Installing takes a minute or two: use `TissDbInstallation`, which does it on another thread. `connect()` never installs anything. Names that TissDB
would misunderstand in a URL or a query are refused. There is no function for creating an index: a
TissDB without the [patch](tissdb_patch.md) crashes when one gets more than about 200 different values.

## TissDB

The editor uses `$QUANTA_HABA_TISSDB` (an executable), `~/.quanta_haba/tissdb/bin/tissdb`, a `tissdb` next to its own executable, or one on the
`PATH`. If there is none, it asks when it starts, and again when the context editor is used, where to install TissDB from:

- **Install from Repository:** `git clone` of `https://github.com/drtamarojgreen/quanta_tissu` (`$QUANTA_HABA_TISSDB_REPO` overrides it) into
  `~/.quanta_haba/tissdb/src`, then a build.
- **Install from Local Folder:** a `quanta_tissu` checkout, which is built but not changed, or a folder that contains a built `tissdb`. Proposed is
  `$QUANTA_TISSU_DIR`, a `quanta_tissu*` folder next to the editor's checkout or one of its parents, or one in the user's home
  folder, `Uploads`, `Downloads`, `Documents` or `Desktop`.
- **Not Now:** everything except the context editor works. Setting `$QUANTA_HABA_TISSDB` to any value turns the question off.

![The dialog with the repository, the local folder and the three buttons](images/editor_install_tissdb.png)

`haba-editor --install-tissdb` installs without asking: from a checkout near the editor or `$QUANTA_TISSU_DIR`, else from the repository.

It is built with `make` and `g++` outside the source folder (one to two minutes, once), with optimization, which TissDB's own
Makefile leaves off. `scripts/install.sh --with-tissdb` does this during installation.

The editor runs its own server on 127.0.0.1 (port 9886 or the next free one) with its data in `~/.quanta_haba/tissdb/data`.
A document can be open in one editor window only: opening it in another one shows a popup that says so, and that window keeps the document it had. All editor windows share the server, the last one stops it, and it is restarted if it dies. `$QUANTA_HABA_TISSDB_PORT` uses a TissDB
that is already running instead.

TissDB is built from its sources as they are. A separate [patch](tissdb_patch.md) fixes bugs in them; neither the build
nor the installers read it, and the editor works with and without it. After changing TissDB, run `haba-editor --install-tissdb` (or
build the editor again on Windows): a TissDB that is already installed is not built again by itself. Documents are kept. Each document is a
database of its own, in the file `~/.quanta_haba/tissdb/data/haba_ctx_*/wal.log`.

**On Windows** compilers are rare, so TissDB is built together with the editor: `make build-win`, or CMake natively, puts
`tissdb.exe` next to `gui_editor.exe` when it finds a `quanta_tissu*` folder next to this checkout (or `-DHABA_TISSDB_SOURCE=...`), and
`scripts\install.ps1` installs it. Without it the editor asks, as on the other
systems; building needs `g++` from MinGW-w64, and Git for the repository. A folder with a built `tissdb.exe` needs neither.

Things to know about TissDB as a store:

- **TissDB also holds the pages in its own memory**, about 60 MB for a 50 MB document. The three pages in memory apply to the editor.
- The file of a database grows with every stored edit. The editor drops a saved document's database when it is more than
  four times as large as the text (plus 8 MB).
- Saved documents are only a cache there and are dropped beyond 64 MB (`TissDbLibrary::cacheLimit`); documents with unsaved
  edits always stay.
- **Its access token is a fixed, public value.** Other users logged in to the same computer can reach 127.0.0.1 and read
  the documents kept there. Do not use the context editor for confidential text on a shared computer.
- The editor sends one request at a time, so it also works with a TissDB without the patch, which does not lock its collections.
- Its request log is switched off for this private server: it would grow with every page turned.

## Insert and overwrite

The Insert key, or the button at the right end of the status bar, switches between inserting and overwriting. When overwriting, the cursor is a block over the
character that typing replaces. Line breaks are never overwritten, a selection is replaced as usual, and Enter, Tab and pasted text are always inserted. What is typed in
one go is one undo step. The mode also applies to the text boxes of the presentation editor. Ctrl+Insert copies and Shift+Insert pastes.

## Fonts and styles

![A formatted document with its title selected](images/editor_styles.png)

The toolbar has font, size, bold, italics (Ctrl+B, Ctrl+I), underline (Ctrl+U), Copy and Paste. They change the selected text, or without a selection what is
typed next. New text looks like the text it follows or replaces; so does what *Replace All* inserts. Every change is one undo step. Copying inside the editor keeps
fonts and styles, text for other programs is plain.

Each page stores its styles next to its text (`RichText`), in TissDB as the field `format` and in [`.habad`](habad_format.md) files. Text files cannot hold them: saving to
one asks whether to save as `.habad` instead. A font that is not installed is replaced by the usual one and stays in the document.

## Spelling

![The list of dictionaries with favorites at the top](images/editor_dictionaries.png)

Hunspell (`libhunspell`) and its dictionaries are used if they are installed; they usually are, because LibreOffice and
Firefox use them. On Windows it is the spelling checker of Windows (8 or later) with the languages installed in its settings. The dictionary follows the interface language and the system's region and can be changed at the top right.
The star beside a dictionary in the list (or Space) puts it at the top, under *Favorites*. Checked are the pages in memory only, word by word with a cache. Numbers, addresses, file names and identifiers are
skipped. Your own words are kept in `~/.quanta_haba/dictionary.txt`. F7 goes through the misspellings of the current page and the next;
as that moves the window of pages, pressing it again works through the document.

## Not covered

- The Python editor does not have this workspace.
- The Windows build has been tested under Wine, not on Windows itself. Wine has no spelling checker, so that part was tested against a
  stand-in for Windows' interface (`tests/c/test_spell_windows.cpp`). Characters beyond U+FFFF (emoji) are shown as boxes there.
- The macOS build has not been compiled or run (like the rest of the Cocoa editor).
- No images, tables, alignment or colours. A `.haba` file opens as its source.
- Deleting or replacing the whole text of a very large document by hand (Ctrl+A) handles every page and takes seconds.

## Tests

```bash
ctest -R "ContextTests|UiTests"
```

`tests/c/test_tissdb.cpp` covers the connector. `tests/c/test_context.cpp` covers the core: 3000 random edits against a plain string, random fonts and styles against a
style per character, `.habad` files and damage to them, interrupted edits, find and replace, installing from a repository and a folder, and a real TissDB that is killed while editing (skipped if none is installed; set
`QUANTA_HABA_TISSDB`). `tests/c/test_context_view.cpp` drives the workspace without a display: toolbar, scrollbar,
list of dictionaries, the question about TissDB, saving. It also checks which pages selecting a preview reads, in memory and with a real TissDB.
