# Multiple editors open at once

**Design plan, second version. Status: proposal, nothing here is implemented.** It covers the C++ editor on Windows, Linux and macOS. This version adds several
instances of the application on one desktop, which changes the order of the work and replaces the earlier idea of several windows in one process. What is marked as tried was run
with the present editor on Linux; everything else is design.

**Words used here.** An *instance* is one running `haba-editor`: one process with one main window. A *document* is an open file or a new one without a file. A *tab* shows one document, a *pane* is
a row of tabs.

## 1. Summary

There are two ways to have several editors open, and people use both at the same time: several instances side by side on the desktop, and several documents in one of them.

**Instances** work today: start the editor twice. They share one TissDB and survive each other's crashes. But they know nothing of each other, and that already loses
work (section 3). **Documents in one window** do not work today: a window holds at most one presentation, one graphics document and one large text.

The plan:

1. **Instances that cooperate.** A file is open in one instance only, and opening it again goes to that window. Settings reach all instances. Nobody overwrites what another one saved.
2. **Tabs** in every instance. Opening a document never replaces another one.
3. **Two panes**, so that two editors are visible in one window.
4. **Tabs move between instances.** A tab can be given a window of its own, or be sent to another one.

Cooperation comes first. It is useful without tabs, it is the smaller step, and it repairs losses that happen now.

```
  Desktop
  ┌ notes.habad - Haba Editor ──────────┐   ┌ scene.habab - Haba Editor ─────────┐
  │ notes.habad ×│*talk.haba ×│ +       │   │ scene.habab ×│ +                   │
  │ ┌───────────────┬─────────────────┐ │   │                                    │
  │ │ active editor ║ other pane      │ │   │                                    │
  └─┴───────────────┴─────────────────┴─┘   └────────────────────────────────────┘
        instance 1, own process                   instance 2, own process
              │        │                                │        │
              │        └──── "go to talk.haba" ─────────┘        │      messages between instances
              ├───────────── ~/.quanta_haba ─────────────────────┤      settings, list of instances, locks
              └───────────── one TissDB server ──────────────────┘      large texts
```

## 2. Goals

| # | Goal | How to tell it is reached |
|---|---|---|
| G1 | Any number of instances and documents, also several of one kind | Three instances with three documents each, on two virtual desktops |
| G2 | A file is never edited in two places by accident | Opening `talk.haba` from the file manager while it is open anywhere shows that window |
| G3 | Nothing is lost | No instance overwrites the file, settings or profiles another one has saved. Closing asks about every unsaved document. *Cancel* leaves everything as it was |
| G4 | Instances are independent | Killing one leaves the others working, and only its own documents are offered for recovery |
| G5 | Two editors visible at once in one window | Text can be typed in one pane while the other shows its document |
| G6 | One document costs as little as today | Start-up, typing and memory of one instance with one tab stay within the variation of today's [measurements](large_document_comparison.md) |
| G7 | Hidden documents are cheap | A tab in the background uses no processor time unless it runs a job |
| G8 | The same on every platform | The rules are in shared code and tested without a display |

**Not included:** the same document in two panes or two instances at once (section 11), floating windows inside the main window, instances on different computers, and the
Python editor. That one shares `settings.json`, so it has to keep working beside new instances.

## 3. Where things stand

### Several instances, tried

Several instances with one home folder on one display, ended in different ways. The rows about the killed server, the symbolic link, the lost object, the settings and
the installation come from small programs that use the editor's own classes, the others from the editor itself.

| What was done | Result |
|---|---|
| Second instance started | Shares the TissDB server of the first. Each instance needs about 20 MB with a small document, the server 1 MB |
| First instance closed | The second goes on with the same server |
| Server killed five times while three processes edit (3 runs) | It is started again each time. No step failed, and all stored pages are correct |
| One instance killed with unsaved text | The others are not affected. Starting it again: "Unsaved edits were restored" |
| Last instance closed normally | The server ends too |
| All instances ended by a signal, as at log-out | The server stays until the next instance ends normally |
| The same large text opened again | Refused: a popup says "already open in another editor window". It does not lead to that window |
| ... through a symbolic link | **Not recognised.** It is open twice; only saving notices that the file has changed |
| The same presentation or scene opened twice | **Opened twice, without a word** |
| Two instances each add an object to the same scene and save | **One object is lost.** The second save is accepted without a question |
| Two instances change different settings | **The first change is lost** |
| Two instances install TissDB at the same moment | One reports an error although TissDB is installed; no damaged program in 20 attempts |
| Text copied in one instance, which is then closed (Linux, no clipboard manager) | **The clipboard is empty.** Fonts and styles are never offered to another instance |

### What else stands in the way

| Today | Where | Consequence |
|---|---|---|
| **A presentation does not know whether it has unsaved changes** | `PresentationView`, `confirmExit()` | New, Open and Exit discard an edited presentation **without asking** |
| Saving a presentation or scene does not look at the file first | `savePresentation()`, `Session::save()` | Changes of other instances and other programs are overwritten |
| Every instance writes all settings, and all External Models profiles, as it read them at its start | `Settings::save()`, `ConfigManager` | The last one to save undoes the others |
| A theme or language chosen in one instance does not reach the others | `applySettings()` | Windows of one program look different |
| Nothing handles the end of the session | No `WM_QUERYENDSESSION`, no `SIGTERM` | Logging out ends all instances without a question. Large texts survive, presentations and scenes do not |
| One pointer per kind of document, and two flags | `MainWindow.cpp`, `gui_editor.cpp`, about 75 lines each | A second document of a kind replaces the first |
| *No* to the question about unsaved changes discards a text at once | `ContextView::confirmClose()` | *No* for one document and *Cancel* for the next would still lose the first |
| `cancel()` stays in force for the connection | `TissDbConnector::cancelled_` | Tried: with two documents on one connection, cancelling a job of one cuts off both at the next restart of the server |
| *New* in the context editor first looks for a text left by a crash | `ContextView::load("")` | After a crash, *New* brings back an old document, in whichever instance is first |
| Window titles begin with the name of the program | `updateTitle()` | In a full task bar all instances read "Haba Editor - ..." |
| On Windows the toolkit has one child window and one global pointer for dialogs | `Win32Platform::createWindow()`, `hostCalls` | No second context editor in the same window |

### Several documents in one process, tried

Five 10 MB text documents over one `TissDbLibrary`: 0.7 to 1 MB each in the process and 12 to 14 MB each in TissDB, all five stored correctly. Going to another page took 0.7 ms (95%: 1.0 ms), and 1.9 ms (3.4 ms) while another
document ran *Replace All*. So tabs need only one connection per instance. The program had no views; their memory has to be measured.

## 4. Alternatives

**How should several windows be made?**

| | For | Against |
|---|---|---|
| **A. One process per window, cooperating** (**recommended**) | Works today. A crash, a hanging dialog or a long rendering affects one window. No change to menus and modal dialogs | Messages between processes. About 20 MB each. Moving a tab needs a handover |
| B. One process for all windows | Moving tabs is easy, settings are shared by themselves | A crash takes everything. Modal dialogs, menus and quitting have to work per window in three platform layers. Starting the editor again needs messages anyway |
| C. Only one window allowed, a second start adds a tab | Simple, nothing can be open twice | Takes away what works today, poor with two screens or virtual desktops |
| D. Leave instances alone, only add tabs | No messages | The losses in section 3 stay |

**How should several documents be shown in one window?**

| | For | Against |
|---|---|---|
| **E. Tabs and two panes** (**recommended**) | Covers comparing and copying | Narrow panes need care |
| F. Any number of nested panes | Flexible | Much more layout and keyboard work for a rare need |
| G. Floating windows in the main window | Familiar from old programs | Managed by hand, no counterpart on macOS |

A and E together: whoever likes windows uses windows, whoever likes tabs uses tabs.

## 5. Cooperating instances

New library `haba_instances` (`src/c/app/instances`), without UI. It uses the locks, atomic files and file stamps that `Os.h` has already.

### 5.1 Who is there

Each instance keeps one entry, `~/.quanta_haba/windows/<random id>.json`, and holds a lock on `<random id>.lock` as long as it runs:

```json
{"protocol": 1, "version": "1.0.0", "pid": 4711, "channel": "<name>", "session": "<display or Windows session>",
 "lastActive": 1798810000, "bounds": [40, 60, 1320, 840], "active": 1,
 "documents": [{"kind": "text", "path": "/home/user/notes.habad", "pane": 0, "unsaved": true},
               {"kind": "presentation", "path": "/home/user/talk.haba", "pane": 0, "unsaved": false}]}
```

- **The lock says whether an instance is alive,** not the process number, which can be used again. The operating system gives it up even after a crash.
- An entry whose lock is free was left by a crash. It says which documents that window had (section 5.6).
- An instance that ends normally removes its entry.
- Entries hold paths and no text. The folder is readable by the user only.

### 5.2 How they talk

A local channel per instance: a Unix socket on Linux and macOS, a named pipe on Windows, open to the same user only. Not a port on 127.0.0.1, which every user of the computer can reach.

| Message | Meaning | Answer |
|---|---|---|
| `hello` | protocol and version | the same |
| `open` | open these files, with permission to come to the front | what was opened, what was refused |
| `show` | bring the window and this document to the front | done |
| `settings` | the settings file has changed | none |
| `take` | take over this document (section 5.7) | taken or refused |

Messages can open files and move windows, never run anything. An instance that does not answer within two seconds counts as hanging: the sender goes on alone and says so. Instances with another protocol are not
spoken to. The locks below still hold between them, so an update can be installed while older instances run.

### 5.3 One file, one instance

`~/.quanta_haba/open/<hash>.lock` is held for every open file, of every kind.

- **The hash is made from the resolved path:** symbolic links followed, on Windows and macOS without regard to upper and lower case. Not from the file's number on the disk, because saving replaces the file.
- **Opening a file that is open** sends `show` to its instance. If that one hangs, or is in another session of the user, a dialog offers *Open a Copy* (without a file name) or *Cancel*. Today's popup only says that the file is open.
- **The lock is for the instances of one user.** Other programs, other users and hard links are covered by the next rule.

**Before saving, every kind of document compares** size and time of the file with what it was when read or saved. Large texts do this already. If it differs: *Overwrite*, *Save As...*, *Cancel*. The temporary file for
saving gets a random name; that of scenes is the same for every instance now.

### 5.4 Where a file opens

| Started with | Result |
|---|---|
| no file | A new instance |
| a file that is open somewhere | Its window comes to the front |
| another file | As set in *Settings ▸ Open files in*: *a new window*, or *the last used window on this desktop* |
| `--new-window` | A new instance in any case, except for a file that is open already |
| several files | One window with a tab for each |

**"On this desktop"** means the same display or Windows session, and the same virtual desktop: nobody wants to be taken to another one because a file was opened here. On X11 the window manager knows this
(`_NET_WM_DESKTOP`), on Windows `IVirtualDesktopManager`. If it cannot be found out, a new window opens.

**Coming to the front** is something window systems allow only with permission. The instance that was just started has it and passes it on: the start-up or activation token on Linux, `AllowSetForegroundWindow` on
Windows. Without it the task bar entry blinks, which is acceptable.

**File ▸ New Window** (Ctrl+Shift+N) starts an instance with the same theme. The menu entry on Linux and the jump list on Windows get *New Window* as well.

### 5.5 What is shared

| | Between instances | In one instance | Per document |
|---|---|---|---|
| **Settings** | File; saving changes only what was set here, under a lock, on top of what the file has now. `settings` tells the others, and each also looks when its window becomes active | Read once | – |
| **Theme, language** | Follow at once in all windows | – | – |
| **External Models profiles** | Same rule as settings | – | – |
| **User's dictionary** | Words are appended already, so none is lost. Others read it again when their window becomes active | Shared | Chosen language |
| **TissDB server** | One, as today | One connection for all tabs | A database and a lock |
| **Clipboard** | Text, and fonts and styles in a format of our own (`application/x-haba-rich`). On closing, the contents are handed to the clipboard manager, if there is one | – | – |
| **Insert or overwrite** | – | All text boxes | – |
| **Window list** | View ▸ Windows: all instances and their active documents | – | – |
| **Undo, caret, zoom, find text** | – | – | Its own |

Two things stay separate on purpose. *Sign-in for External Models* waits on a fixed port, so a second one at the same time has to say that another window is signing in. *Rendering* uses all processor cores in each
instance; two renderings take turns and need twice the time.

**TissDB is missing.** Only one instance asks: it holds `install.lock` while its dialog is open. The others wait, and go on by themselves when TissDB is there. On Windows a running `tissdb.exe` cannot be replaced, so an
update of TissDB has to wait until the last instance has closed. The dialog says so.

### 5.6 Crash, log-out, next start

- **One instance crashed.** The next one that starts finds its entry with a free lock, takes it over (only one can get the lock) and offers to restore that window. Large texts come back with their unsaved edits. Presentations and scenes come
  back as last saved until they have recovery copies, which belong to phase 5.
- **Log-out.** Each instance answers `WM_QUERYENDSESSION` or `SIGTERM`: large texts and recovery copies are written first, then unsaved documents are asked about, if the system leaves time. Entries stay, so that all windows can
  come back.
- **Last session.** If switched on, the first instance to start brings back all windows that were open at the last log-out or *Close All Windows*, each at its place and as an instance of its own. Further instances start empty.
- **New always gives an empty document.** Restoring is a question of its own.

### 5.7 Moving a tab to another window

Dragging a tab out of the window, or **View ▸ Move to New Window** and **Move to Window ▸ ...**

1. The giving instance writes everything down: large texts into TissDB, where their unsaved edits are kept anyway; presentations and scenes into a recovery copy.
2. It sends `take` with the kind, path, copy, caret, zoom and whether there are unsaved changes.
3. The receiving instance says that it is ready. Only then does the giver release its locks.
4. The receiver takes the locks, opens the document and confirms. Then the giver removes its tab and the copy.

If anything fails before step 4 is confirmed, the giver tries to take its locks back. If it gets them, it keeps the tab. If not, the receiver has them, and with them the document: the confirmation was only lost. Undo history is not moved; the dialog says so the first time. While a job runs, a tab cannot be moved.

## 6. Several documents in one window

### 6.1 One interface for every document

The main window talks to an interface instead of to three kinds of views. Most of it exists under similar names.

```cpp
// editor/EditorDocument.h - shared by both main windows, no UI types.
class EditorDocument {
public:
    virtual ~EditorDocument() = default;
    virtual std::string kind() const = 0;          // "presentation", "2d", "3d", "anim2d", "anim3d", "text"
    virtual std::string path() const = 0;          // "" while it has no file
    virtual std::string displayName() const = 0;   // without the *
    virtual bool dirty() const = 0;
    virtual bool busy() const = 0;                 // loading, saving, replacing

    virtual bool save(bool ask) = 0;
    virtual void discard() = 0;                    // called only when the whole closing has been decided
    virtual void undo() = 0;
    virtual void redo() = 0;
    virtual void find() = 0;

    virtual void shown() = 0;                      // becomes visible: continue drawing
    virtual void hidden() = 0;                     // stop playback and timers, give back pixel buffers
    virtual bool can(Command c) const = 0;         // enables menu items: Replace, Import OBJ, Run Script, ...
};
```

| | Presentation | Graphics | Large text |
|---|---|---|---|
| `dirty()` | **new:** compare with what was last saved | `Session::dirty` | `PageDocument::dirty()` |
| `save`, `undo`, `redo` | move from `MainWindow` into an adapter | exist | exist |
| `discard()` | nothing | nothing | `closeDocument(true)`, taken out of `confirmClose()` |
| `hidden()` | cancel the preview timers | stop the timeline, free `pixels_` | write edited pages to TissDB |

### 6.2 The list of documents

`DocumentManager` (in `src/c/app`, no UI) owns the documents and makes all decisions. Both main windows only draw what it says.

```cpp
struct Pane { std::vector<EditorDocument*> tabs; int active = -1; };

class DocumentManager {
public:
    EditorDocument* active() const;                // what the menus act on
    EditorDocument* findOpen(const std::string& path) const;   // by file identity, not by spelling of the path
    void add(std::unique_ptr<EditorDocument> d, int pane);     // next to the active tab
    void activate(EditorDocument* d);
    void move(EditorDocument* d, int pane, int position);
    bool close(std::vector<EditorDocument*> which);            // false: cancelled, nothing was closed
    bool split() const;
    // Questions and drawing belong to the window.
    std::function<Answer(EditorDocument&)> askToSave;
    std::function<void()> changed;
};
```

**Closing has two phases.** First every unsaved document is asked about, and *Yes* saves it. Nothing is discarded yet. Only when no question was cancelled and
every save succeeded, `discard()` and removal follow. *Exit* is `close(all)` for this window; *Close All Windows* asks every instance to do the same. With more than one unsaved document a single dialog lists them: *Save All*, *Discard All*,
*Cancel*, or choose individually.

**Opening** looks first in this instance, then in the others (section 5.3). Otherwise the document gets a new tab. One exception keeps
today's feeling: an untouched, unnamed document is replaced.

Run Script, Model Demo, macros and HTML export act on the active presentation, and are disabled when another kind of document is active. Their messages name the document.
Git uses the folder of the active document, as now.

### 6.3 TissDB

- **Cancelling belongs to a job, not to the connection.** `connect()` and the installation get a token of their own. `~ContextView()` cancels only its own job.
- **Cleaning up** (`prune`) skips documents that are locked, in this and in other instances.
- If the server has to be restarted, the first request does it and the others wait, between instances too. This works today.

### 6.4 Widgets

**Linux and macOS.** `TabWidget` has fixed pages and nothing to close them, so the document tabs are a new widget:
- `DocumentTabs`: title with `*` for unsaved changes, a close button, a spinning mark while busy. Middle click closes, dragging moves. When there is no room, tabs shrink
  and the rest is in a list at the end (the drop-down box with type-to-find exists).
- `SplitView`: two children and a bar to drag. Double click makes the halves equal.

**Windows.** The tabs and the bar are drawn by the Win32 editor with its own themed controls. For the context editor there are two ways:

| | |
|---|---|
| **One child window per context editor** (recommended) | `Win32Platform` keeps a list of windows instead of one, and `ContextPanel` passes its own `ContextHostCalls` to its view instead of setting the global pointer. Each tab is then an ordinary child window, like the other editors |
| One child window that holds all context editors | Less change in the platform code, but a context editor could not be in one pane while a Win32 editor is in the other |

## 7. How it behaves

**Tabs**

| Action | Keys | Menu |
|---|---|---|
| Next, previous tab | Ctrl+Tab, Ctrl+Shift+Tab (macOS: ⇧⌘] and ⇧⌘[) | View ▸ Next / Previous Document |
| Tab 1 to 8, last tab | Ctrl+1 to 8, Ctrl+9 | View ▸ list of open documents |
| Close | Ctrl+W | File ▸ Close |
| Save all | Ctrl+Alt+S | File ▸ Save All |
| Close the others, copy the path | – | Right click on the tab |

Ctrl+Page Up and Page Down stay with the context editor, where they turn pages. Two files of the same name show their folder as well.

**Panes**

| Action | Keys | Menu |
|---|---|---|
| Split side by side, one above the other, or not at all | `Ctrl+\` (switches) | View ▸ Split |
| Go to the other pane | F6 | View ▸ Other Pane |
| Move the document to the other pane | Shift+F6 | View ▸ Move to Other Pane, or drag the tab |

- The active pane has a coloured line under its tab. The title of the window, menus and shortcuts follow it.
- A pane whose last tab is closed disappears. Splitting with one document shows the start page in the second pane: *New*, *Open* and, from phase 5, recent files.
- Both panes keep drawing. Only the active one plays an animation; the other shows its current frame.

**Narrow panes.** Half of a 1320 pixel window is 660 pixels. There the context editor would be left with about 440 for its pages, and its toolbar would take two or three rows. So:
- a pane is at least 480 pixels wide, and splitting side by side is offered only when two fit;
- below 700 pixels the page graph, and the side panels of the graphics editors, fold into a strip that opens over the document;
- below 700 pixels the presentation editor shows source and preview as two tabs instead of two columns.

**Windows**

| Action | Keys | Menu |
|---|---|---|
| New window | Ctrl+Shift+N | File ▸ New Window |
| Go to another window | the desktop's own keys | View ▸ Windows |
| Move the document to a window of its own, or to another one | – | View ▸ Move to New Window / Move to Window, or drag the tab |
| Close this window, or all | Ctrl+Q | File ▸ Exit, File ▸ Close All Windows |

- **Titles begin with the document:** `*notes.habad - Haba Editor`. The task bar shows what is in which window, and groups them, because all instances have the same window class.
- **Places.** Size and position are remembered. A new window opens a little beside an existing one, not exactly on top of it.
- **Exit closes one window.** Nothing else on the desktop changes.

**Files changed by other programs** are checked when their tab is shown and when the window becomes active. If there are no unsaved changes the file is read again, otherwise the user is asked.

## 8. Phases

Each phase can be released on its own.

| Phase | Content | Done when | Size |
|---|---|---|---|
| **0. Stop losing work** | Unsaved changes of presentations. Comparing before saving, for all kinds. Random names for temporary files. Save only changed settings and profiles, under a lock. Separate "ask" from "discard" | The lost object, the lost setting and the silent discarding of presentations are tests, and they pass | Small |
| **1. Cooperating instances** | `haba_instances`: entries, locks, channel. Going to the window that has a file. New Window, window list, settings in all windows, one installation at a time, titles, places | G2, G3 and G4 with three instances on two virtual desktops, on Linux and Windows | Medium |
| **2. Foundation for tabs** | `EditorDocument`, adapters, `DocumentManager`, still with one document of each kind. Cancel per job | No visible change, all tests pass, the flags `graphicsActive` and `contextActive` are gone | Medium |
| **3. Tabs** | `DocumentTabs` on both front ends, several child windows on Windows, Save All, opening in the last used window | G1, G6, G7 | Large |
| **4. Two panes** | `SplitView`, active pane, folding side panels | G5 | Medium |
| **5. Sessions** | Recovery copies for presentations and scenes, restoring crashed windows, log-out, last session, recent files | Log out with three windows and six unsaved documents, log in, and everything is there | Medium |
| **6. Moving tabs between windows** | Handover, dragging out | Killing either instance at any step loses nothing | Medium |

Phases 0 and 1 do not depend on the others and are worth having even if no tabs are ever built. Phase 2 carries the risk, because it rebuilds both main windows without adding anything visible; it should not be mixed with phase 3.

## 9. Tests

- **Several real processes** (new, without a display): a driver starts three to ten instances in one home folder, lets them open, edit, save and end at random, and kills some with `SIGKILL`. Afterwards every file has the content of a save that was
  confirmed, all settings are there, no lock is left, and no TissDB server runs.
- **Each row of "tried" in section 3** that is printed in bold becomes a test with the result turned round.
- **Handover:** both instances are stopped after every single step, as the tests of the page graph do today.
- **Channel:** an instance that hangs, one that sends nonsense, one with another protocol, one that ends in the middle of an answer.
- **`DocumentManager` with stand-in documents:** thousands of random sequences with failing saves and cancelled questions. No unsaved document may be gone unless the user chose *No* and the closing was completed.
- **With a window manager:** coming to the front, virtual desktops, two screens. By hand on GNOME, KDE and Windows, since virtual displays have no desktops.
- **Windows under Wine** for the logic. Named pipes, focus and `IVirtualDesktopManager` need real Windows.
- **Measured before and after:** start-up, typing and memory with one document; memory of an instance, of a hidden tab of each kind; the time from opening a file to seeing it in the running window.

## 10. Risks

| Risk | Answer |
|---|---|
| The home folder is on a network drive, where locks can be unreliable | The comparison before saving still protects files. Detect it and say so once |
| A hanging instance blocks a file | Two seconds, then *Open a Copy*. Its lock is free as soon as it is ended |
| Wayland gives windows no position and no virtual desktop | The editor uses X11, there through XWayland. Where nothing can be found out, a new window opens |
| Old and new versions at the same time, and the Python editor | The protocol has a version. The format of `settings.json` does not change. Versions from before phase 1 hold no locks, but the comparison before saving notices them |
| Memory with many graphics documents or instances | `hidden()` frees pixel buffers. Undo histories have a limit each (64 MB for large texts, 300 complete copies for presentations) and may need a common one |
| Both main windows drift apart | Rules live in `haba_instances` and `DocumentManager`; the windows only draw and pass on input |
| macOS | Users expect one program with several windows, and Finder sends files to the running program, which the editor does not accept yet. Several processes mean several icons in the Dock. To be decided once the editor has been built on a Mac |

## 11. Left out, and to be decided

**The same document in two places** is left out on purpose. A `PageDocument` keeps one window of pages in memory, around one current page. Two views would need two such windows and a way to tell each other about edits; two
instances would need that between processes.

1. **Where should files open by default?** Proposed: in a new window, as today. After phase 3 the last used window on the same desktop is worth trying as the default.
2. **Should the last session come back by itself?** Proposed: only when switched on. Windows that crashed are always offered.
3. **Are two panes enough?** Proposed: yes, until somebody needs three.
4. **Should a window stay open when its last tab is closed?** Proposed: yes, with the start page, if it is the only instance; otherwise it closes.
