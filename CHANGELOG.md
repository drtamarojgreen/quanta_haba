# Changelog

Notable changes to QuantaHaba. The format follows [Keep a Changelog](https://keepachangelog.com/). The newest changes are at the top.

## Unreleased

### Added

**Context editor** (C++ editor on Windows and Linux; written for macOS but not yet compiled there)
- Large text documents, edited as a graph of pages stored in TissDB. Only the current page and its nearest neighbours are in the editor's
  memory. The panel on the right shows the pages as a graph, near pages larger. See [`docs/context_editor.md`](docs/context_editor.md).
- Find and replace over the whole document, with the matching pages marked in the graph. *Replace All* is one undo step.
- Spell checking of the current page and its neighbours, with Hunspell or the spelling checker of Windows. The list of dictionaries has a
  scrollbar, and starred dictionaries are listed first under *Favorites*.
- A toolbar with font, font size, bold, italics, underline, Copy and Paste. Ctrl+B, Ctrl+I and Ctrl+U work too.
- Unsaved edits are restored after a crash.
- A document that is already open in another editor window is not opened twice. A popup says so, and the window keeps what it had open.

**Insert and overwrite mode** (C++ editor)
- The Insert key switches the mode in the context editor and the presentation editor. When overwriting, the cursor is a block over the character
  that typing replaces. The context editor also shows the mode in the status bar, as a button.

**Files**
- `.habad`, a binary format for large texts and presentations. It keeps fonts and styles and notices damage. See
  [`docs/habad_format.md`](docs/habad_format.md). The installers register the file type.
- Saving formatted text as a text file asks whether to save it as `.habad` instead.

**TissDB**
- If TissDB is missing, the editor asks at start-up whether to install it from the repository or from a local folder. Nothing is installed
  without asking.
- `TissDbConnector`, a connector to TissDB that other parts of the editor can use.
- `haba-editor --install-tissdb`, and `--with-tissdb` for `scripts/install.sh`.
- [`docs/tissdb_patch.md`](docs/tissdb_patch.md) describes a separate patch for five bugs in TissDB. The editor works with and without it.

**Documentation and tools**
- A comparison with LibreOffice Writer, GNOME Text Editor and GNU Emacs on documents of 1, 10 and 50 MB:
  [`docs/large_document_comparison.md`](docs/large_document_comparison.md), with the benchmark in `bench/`.
- A comparison of editing a thousand-page document in the context editor, LibreOffice Writer and GNOME Text Editor, in the README.
- Screenshots of the context editor in the README. `scripts/capture_screenshots.sh` makes all of them.
- Help topics for the context editor in all five languages.
- This changelog.

### Changed
- Scrollbars of the C++ editor's own toolkit are 16 pixels wide instead of 12 and easier to see.
- All drop-down lists of that toolkit open as a box with a scrollbar. Typing letters finds an entry.
- In *Save As*, the chosen file type decides the extension (Linux and macOS).

### Fixed
- `scripts/install.sh` no longer warns that the programs are not on the `PATH` when the folder is there under another name, for example through a
  symbolic link.

### Known issues
- The Windows build has been tested under Wine only.
- The Python editor has no context editor and does not open `.habad` files.
- A `.habad` file with fonts or styles needs an editor that has the toolbar.
- `cli_editor` does not stop when its input ends. `tui_editor.cpp` does not compile on Linux and is not part of any build.

## 1.0.0

The version the editor reports. Changes up to here were not recorded in this file.
