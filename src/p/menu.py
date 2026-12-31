import tkinter as tk
from tkinter import messagebox
import tkinter.font as tkFont
import subprocess
import os

try:
    from .i18n import tr
    from .help_window import GRAPHICS_TOPIC, SHORTCUTS_TOPIC, show_help
except ImportError:
    from i18n import tr
    from help_window import GRAPHICS_TOPIC, SHORTCUTS_TOPIC, show_help

def enable_menu_tab_navigation(root):
    """Tab / Shift+Tab in an open menu move to the next / previous menu of the menu bar (like the
    arrow keys), matching the C++ editor. F10 already opens the first menu. Applies to Tk-drawn
    menus (X11); Windows and macOS show native menus, which Tk does not let scripts intercept."""
    def move(event, direction):
        # Menus posted from the menu bar are Tk-internal clones (".#!menu.#!menu#!menu"), so
        # event.widget may be a plain path string: call Tcl with the path.
        try:
            root.tk.call("tk::MenuNextMenu", str(event.widget), direction)
        except tk.TclError:
            pass
        return "break"  # keep the default Tab binding from moving the focus elsewhere
    root.bind_class("Menu", "<Tab>", lambda e: move(e, "right"))
    root.bind_class("Menu", "<<PrevWindow>>", lambda e: move(e, "left"))  # Shift+Tab on every platform


class MenuBar:
    """
    Manages the creation of the menu bar and its associated commands for the QuantaDemoWindow.
    """
    def __init__(self, window):
        """
        Initializes the MenuBar.

        Args:
            window: An instance of the HabaEditor or QuantaDemoWindow class.
        """
        self.window = window
        self.menubar = tk.Menu(self.window.master)
        self.window.master.config(menu=self.menubar)
        enable_menu_tab_navigation(self.window.master)
        self.active_profile_var = tk.StringVar()

        # Determine which menu to create based on the window type
        if type(self.window).__name__ == 'QuantaDemoWindow':
            self.create_demo_menu()
        else: # Default to HabaEditor menu
            self.language_var = tk.StringVar(value=self.window.language)
            self.create_editor_menu()

    def set_active_profile(self, profile_name):
        """Sets the selected profile as active in the main window."""
        self.window.active_profile_name = profile_name
        self.active_profile_var.set(profile_name)
        self.window.log_to_console(f"Active OAuth profile set to: {profile_name}")

    def update_external_models_menu(self):
        """Updates or creates the 'External Models' menu with dynamic profiles."""
        # Find the 'External Models' menu or create it if it doesn't exist
        try:
            menu_index = self.menubar.index(tr("External Models"))
            # Menu exists, clear it before repopulating
            # We fetch the existing menu object instead of creating a new one
            external_menu = self.menubar.nametowidget(self.menubar.entrycget(menu_index, "menu"))
            external_menu.delete(0, tk.END)
        except tk.TclError:
            # Menu doesn't exist, create it
            external_menu = tk.Menu(self.menubar, tearoff=0)
            self.menubar.add_cascade(label=tr("External Models"), menu=external_menu)

        external_menu.add_command(label=tr("Configure Profiles..."), command=self.window.open_config_dialog, accelerator="Ctrl+M")
        external_menu.add_separator()

        # --- Dynamic Profile Selection ---
        profiles_menu = tk.Menu(external_menu, tearoff=0)
        external_menu.add_cascade(label=tr("Select Active Profile"), menu=profiles_menu)

        profiles = self.window.config_manager.get_profile_names()
        if not profiles:
            profiles_menu.add_command(label=tr("No profiles configured"), state="disabled")
        else:
            # Set the first profile as active if none is selected or the active one was deleted
            if self.window.active_profile_name not in profiles:
                self.set_active_profile(profiles[0])
            else:
                # Ensure the variable is in sync if it already has a value
                self.active_profile_var.set(self.window.active_profile_name)

            for name in profiles:
                profiles_menu.add_radiobutton(
                    label=name,
                    variable=self.active_profile_var,
                    value=name,
                    command=lambda n=name: self.set_active_profile(n)
                )

        external_menu.add_separator()
        external_menu.add_command(label=tr("Connect Active Profile"), command=self.window.connect_external_model)
        external_menu.add_command(label=tr("Check Authentication Status"), command=self.window.check_auth_status_info)
        external_menu.add_separator()
        external_menu.add_command(label=tr("Disconnect External Model"), command=self.window.disconnect_external_model)

    def create_demo_menu(self):
        """Creates the menu for the QuantaDemoWindow."""
        # --- File Menu ---
        file_menu = tk.Menu(self.menubar, tearoff=0)
        self.menubar.add_cascade(label=tr("File"), menu=file_menu)
        file_menu.add_command(label=tr("New Prompt"), command=self.window.new_prompt)
        file_menu.add_command(label=tr("Load Prompt..."), command=self.window.load_prompt)
        file_menu.add_command(label=tr("Save Prompt As..."), command=self.window.save_prompt)
        file_menu.add_separator()
        file_menu.add_command(label=tr("Launch Code Editor"), command=self.window.launch_haba_editor)
        file_menu.add_separator()
        file_menu.add_command(label=tr("Exit"), command=self.window.master.quit)

        # --- Edit Menu ---
        edit_menu = tk.Menu(self.menubar, tearoff=0)
        self.menubar.add_cascade(label=tr("Edit"), menu=edit_menu)
        edit_menu.add_command(label=tr("Cut"), command=lambda: self.window.prompt_text.event_generate("<<Cut>>"))
        edit_menu.add_command(label=tr("Copy"), command=lambda: self.window.prompt_text.event_generate("<<Copy>>"))
        edit_menu.add_command(label=tr("Paste"), command=lambda: self.window.prompt_text.event_generate("<<Paste>>"))
        edit_menu.add_separator()
        edit_menu.add_command(label=tr("Find..."), command=self.window.find_text)
        edit_menu.add_command(label=tr("Replace..."), command=self.window.replace_text)

        # --- LLM Assistant Menu ---
        llm_menu = tk.Menu(self.menubar, tearoff=0)
        self.menubar.add_cascade(label=tr("LLM Assistant"), menu=llm_menu)
        llm_menu.add_command(label=tr("Process Next TODO"), command=self.window.process_next_task)
        llm_menu.add_separator()
        llm_menu.add_command(label=tr("Start Automation"), command=self.window.start_automation)
        llm_menu.add_command(label=tr("Stop Automation"), command=self.window.stop_automation)
        llm_menu.add_separator()
        llm_menu.add_checkbutton(label=tr("Record Macro"), onvalue=True, offvalue=False, variable=self.window.is_recording_macro, command=self.window.record_macro)
        llm_menu.add_command(label=tr("Play Macro"), command=self.window.play_macro)
        llm_menu.add_separator()
        llm_menu.add_command(label=tr("Clear Console Log"), command=self.window.clear_console)
        llm_menu.add_command(label=tr("Re-initialize Model"), command=self.window.initialize_model)

        # --- External Models Menu ---
        self.update_external_models_menu()

        # --- Help Menu ---
        help_menu = tk.Menu(self.menubar, tearoff=0)
        self.menubar.add_cascade(label=tr("Help"), menu=help_menu)
        help_menu.add_command(label=tr("LLM Assistant Guide"), command=self.show_llm_guide)
        help_menu.add_command(label=tr("About"), command=self.show_about_demo)

    def create_editor_menu(self):
        """Creates the menu for the HabaEditor."""
        # --- File Menu ---
        file_menu = tk.Menu(self.menubar, tearoff=0)
        self.menubar.add_cascade(label=tr("File"), menu=file_menu)
        file_menu.add_command(label=tr("New..."), command=self.window.new_file, accelerator="Ctrl+N")
        file_menu.add_command(label=tr("Open..."), command=self.window.open_file, accelerator="Ctrl+O")
        file_menu.add_command(label=tr("Save"), command=self.window.save_file, accelerator="Ctrl+S")
        file_menu.add_command(label=tr("Save As..."), command=self.window.save_file_as, accelerator="Ctrl+Shift+S")
        file_menu.add_separator()
        file_menu.add_command(label=tr("Import OBJ..."), command=self.window.import_obj)
        file_menu.add_command(label=tr("Export OBJ..."), command=self.window.export_obj)
        file_menu.add_separator()
        file_menu.add_command(label=tr("Render Image..."), command=self.window.render_image)
        file_menu.add_command(label=tr("Render Animation..."), command=self.window.render_animation)
        file_menu.add_separator()
        file_menu.add_command(label=tr("Settings..."), command=self.window.open_settings, accelerator="Ctrl+,")
        file_menu.add_separator()
        file_menu.add_command(label=tr("Exit"), command=getattr(self.window, 'confirm_exit', self.window.master.quit))

        # --- Edit Menu ---
        edit_menu = tk.Menu(self.menubar, tearoff=0)
        self.menubar.add_cascade(label=tr("Edit"), menu=edit_menu)
        edit_menu.add_command(label=tr("Undo"), command=self.window.undo, accelerator="Ctrl+Z")
        edit_menu.add_command(label=tr("Redo"), command=self.window.redo, accelerator="Ctrl+Y")

        # --- View Menu: the presentation editor is one workspace among others ---
        self.workspace_var = tk.StringVar(value=getattr(self.window, 'workspace', 'presentation'))
        view_menu = tk.Menu(self.menubar, tearoff=0)
        self.menubar.add_cascade(label=tr("View"), menu=view_menu)
        view_menu.add_radiobutton(label=tr("Presentation Editor"), value="presentation", variable=self.workspace_var,
                                  command=self.window.show_presentation_editor)
        view_menu.add_radiobutton(label=tr("Graphics Editor (2D / 3D)"), value="graphics", variable=self.workspace_var,
                                  command=self.window.show_graphics_editor)

        # --- LLM Assistant Menu ---
        llm_menu = tk.Menu(self.menubar, tearoff=0)
        self.menubar.add_cascade(label=tr("LLM Assistant"), menu=llm_menu)
        llm_menu.add_command(label=tr("Launch Quanta Demo"), command=self.window.launch_quanta_demo)
        llm_menu.add_separator()
        llm_menu.add_command(label=tr("Run Script"), command=self.window.run_script)

        # --- External Models Menu ---
        self.update_external_models_menu()

        # --- Export Menu ---
        export_menu = tk.Menu(self.menubar, tearoff=0)
        self.menubar.add_cascade(label=tr("Export"), menu=export_menu)
        export_menu.add_command(label=tr("Export to HTML"), command=self.window.export_html)
        export_menu.add_command(label=tr("Export Render to PNG..."), command=self.window.render_image)
        export_menu.add_command(label=tr("Export OBJ..."), command=self.window.export_obj)

        # --- Tools Menu: integration tools for presentation and 3D development ---
        tools_menu = tk.Menu(self.menubar, tearoff=0)
        self.menubar.add_cascade(label=tr("Tools"), menu=tools_menu)
        tools_menu.add_command(label=tr("Run Script"), command=self.window.run_script)
        tools_menu.add_command(label=tr("Document Info"), command=self.window.show_document_info)
        tools_menu.add_command(label=tr("Settings..."), command=self.window.open_settings)
        tools_menu.add_separator()
        tools_menu.add_command(label=tr("Git Status"), command=self.git_status)
        tools_menu.add_command(label=tr("Git Stage Current File"), command=self.git_stage_file)
        tools_menu.add_command(label=tr("Git Commit..."), command=self.git_commit)
        tools_menu.add_command(label=tr("Git Log"), command=self.git_log)

        # --- Help Menu ---
        help_menu = tk.Menu(self.menubar, tearoff=0)
        self.menubar.add_cascade(label=tr("Help"), menu=help_menu)
        help_menu.add_command(label=tr("Help Contents..."), command=self.show_help, accelerator="F1")
        help_menu.add_command(label=tr("Keyboard Shortcuts"), command=lambda: self.show_help(SHORTCUTS_TOPIC))
        help_menu.add_command(label=tr("Graphics Guide"), command=self.show_graphics_guide)
        help_menu.add_separator()
        help_menu.add_command(label=tr("About"), command=self.show_about_editor)

    def show_help(self, topic_id=""):
        """Help ▸ Help Contents… (F1): the shared help topics in the current language."""
        return show_help(self.window.master, topic_id)

    def show_graphics_guide(self):
        return self.show_help(GRAPHICS_TOPIC)

    def show_about_editor(self):
        try:
            try:
                from . import habagfx
            except ImportError:
                import habagfx
            engine = f"{habagfx.version()} - {habagfx.thread_count()} threads"
        except Exception as exc:  # library not built
            engine = tr("graphics engine unavailable ({error})").format(error=exc.__class__.__name__)
        messagebox.showinfo(
            tr("About Haba Editor"),
            tr("Haba Editor") + "\n\n" + tr("Presentation, 2D, 3D and animation authoring for QuantaHaba.") + "\n\n" + engine
        )

    def set_language(self):
        """Calls the editor's method to update the language."""
        self.window.set_language(self.language_var.get())

    def show_llm_guide(self):
        messagebox.showinfo(
            tr("LLM Assistant Guide"),
            "The LLM Assistant processes tasks in the Prompt Editor.\n\n"
            "1. Write tasks starting with 'TODO:'.\n"
            "2. Use 'Process Next TODO' to run one task.\n"
            "3. Use 'Start Automation' to run all tasks sequentially.\n"
            "4. The model will replace 'TODO:' with 'DONE:' upon completion."
        )

    def show_about_demo(self):
        messagebox.showinfo(
            tr("About Quanta Haba Demo"),
            "Quanta Haba Demo\n\nVersion 1.2\n\nA demonstration of a text editor with LLM-powered automation."
        )

    def _find_git_root(self, path):
        """Finds the root of the git repository for a given file path."""
        if not path:
            return None
        start_path = os.path.dirname(os.path.abspath(path))
        current_path = start_path
        while True:
            if os.path.exists(os.path.join(current_path, '.git')):
                return current_path
            parent_path = os.path.dirname(current_path)
            if parent_path == current_path:
                return None
            current_path = parent_path

    # --- Git Feature Methods (should only be called from HabaEditor context) ---
    def _show_git_status_dialog(self, status_text):
        status_window = tk.Toplevel(self.window.master)
        status_window.title("Git Status")
        status_window.geometry("600x400")

        text_widget = tk.Text(status_window, wrap=tk.WORD)
        text_widget.pack(fill=tk.BOTH, expand=True, padx=10, pady=10)
        text_widget.insert(tk.END, status_text)
        text_widget.config(state=tk.DISABLED)

        close_button = tk.Button(status_window, text="Close", command=status_window.destroy)
        close_button.pack(pady=10)

    def git_status(self):
        if not hasattr(self.window, 'current_filepath') or not self.window.current_filepath:
            messagebox.showerror("Error", "No file opened. Please open a file in a git repository.")
            return

        repo_root = self._find_git_root(self.window.current_filepath)
        if not repo_root:
            messagebox.showerror("Error", "The current file is not in a git repository.")
            return

        try:
            result = subprocess.run(
                ["git", "status", "--porcelain"],
                cwd=repo_root,
                capture_output=True,
                text=True,
                check=True
            )
            status_output = result.stdout
            if not status_output:
                status_output = "Working tree clean."
            self._show_git_status_dialog(status_output)

        except FileNotFoundError:
            messagebox.showerror("Error", "Git command not found. Make sure git is installed and in your PATH.")
        except subprocess.CalledProcessError as e:
            messagebox.showerror("Error", f"Error running git status:\n{e.stderr}")

    def git_stage_file(self):
        if not hasattr(self.window, 'current_filepath') or not self.window.current_filepath:
            messagebox.showerror("Error", "No file opened. Please open a file to stage.")
            return

        repo_root = self._find_git_root(self.window.current_filepath)
        if not repo_root:
            messagebox.showerror("Error", "The current file is not in a git repository.")
            return

        try:
            filepath_to_stage = os.path.abspath(self.window.current_filepath)
            subprocess.run(
                ["git", "add", filepath_to_stage],
                cwd=repo_root,
                capture_output=True,
                text=True,
                check=True
            )
            messagebox.showinfo("Success", f"File '{os.path.basename(self.window.current_filepath)}' staged successfully.")

        except FileNotFoundError:
            messagebox.showerror("Error", "Git command not found. Make sure git is installed and in your PATH.")
        except subprocess.CalledProcessError as e:
            messagebox.showerror("Error", f"Error staging file:\n{e.stderr}")

    def _show_commit_dialog(self, repo_root):
        commit_window = tk.Toplevel(self.window.master)
        commit_window.title("Git Commit")
        commit_window.geometry("500x300")

        label = tk.Label(commit_window, text="Enter commit message:")
        label.pack(pady=5)

        commit_message_text = tk.Text(commit_window, height=10, width=60)
        commit_message_text.pack(pady=5, padx=10, fill=tk.BOTH, expand=True)

        def do_commit():
            commit_message = commit_message_text.get("1.0", tk.END).strip()
            if not commit_message:
                messagebox.showerror("Error", "Commit message cannot be empty.", parent=commit_window)
                return

            try:
                subprocess.run(
                    ["git", "commit", "-m", commit_message],
                    cwd=repo_root,
                    capture_output=True,
                    text=True,
                    check=True
                )
                commit_window.destroy()
                messagebox.showinfo("Success", "Changes committed successfully.")

            except FileNotFoundError:
                messagebox.showerror("Error", "Git command not found. Make sure git is installed and in your PATH.", parent=commit_window)
            except subprocess.CalledProcessError as e:
                if "nothing to commit" in e.stderr:
                    messagebox.showinfo("Info", e.stderr, parent=commit_window)
                else:
                    messagebox.showerror("Error", f"Error committing changes:\n{e.stderr}", parent=commit_window)

        button_frame = tk.Frame(commit_window)
        button_frame.pack(pady=10)

        commit_button = tk.Button(button_frame, text="Commit", command=do_commit)
        commit_button.pack(side=tk.LEFT, padx=10)

        cancel_button = tk.Button(button_frame, text="Cancel", command=commit_window.destroy)
        cancel_button.pack(side=tk.LEFT, padx=10)

    def git_commit(self):
        if not hasattr(self.window, 'current_filepath') or not self.window.current_filepath:
            messagebox.showerror("Error", "No file opened. Please open a file in a git repository.")
            return

        repo_root = self._find_git_root(self.window.current_filepath)
        if not repo_root:
            messagebox.showerror("Error", "The current file is not in a git repository.")
            return

        self._show_commit_dialog(repo_root)

    def _show_git_log_dialog(self, log_text):
        log_window = tk.Toplevel(self.window.master)
        log_window.title("Git Log")
        log_window.geometry("800x600")

        text_frame = tk.Frame(log_window)
        text_frame.pack(fill=tk.BOTH, expand=True, padx=10, pady=5)

        text_widget = tk.Text(text_frame, wrap=tk.NONE)

        ys = tk.Scrollbar(text_frame, orient='vertical', command=text_widget.yview)
        xs = tk.Scrollbar(text_frame, orient='horizontal', command=text_widget.xview)
        text_widget['yscrollcommand'] = ys.set
        text_widget['xscrollcommand'] = xs.set

        ys.pack(side=tk.RIGHT, fill=tk.Y)
        xs.pack(side=tk.BOTTOM, fill=tk.X)
        text_widget.pack(fill=tk.BOTH, expand=True)

        log_font = tkFont.Font(family="monospace", size=10)
        text_widget.config(font=log_font)

        text_widget.insert(tk.END, log_text)
        text_widget.config(state=tk.DISABLED)

        close_button = tk.Button(log_window, text="Close", command=log_window.destroy)
        close_button.pack(pady=10)

    def git_log(self):
        if not hasattr(self.window, 'current_filepath') or not self.window.current_filepath:
            messagebox.showerror("Error", "No file opened. Please open a file in a git repository.")
            return

        repo_root = self._find_git_root(self.window.current_filepath)
        if not repo_root:
            messagebox.showerror("Error", "The current file is not in a git repository.")
            return

        try:
            result = subprocess.run(
                ["git", "log", "--graph", "--oneline", "--decorate", "--all"],
                cwd=repo_root,
                capture_output=True,
                text=True,
                check=True
            )
            log_output = result.stdout
            if not log_output:
                log_output = "No commits in repository."
            self._show_git_log_dialog(log_output)

        except FileNotFoundError:
            messagebox.showerror("Error", "Git command not found. Make sure git is installed and in your PATH.")
        except subprocess.CalledProcessError as e:
            messagebox.showerror("Error", f"Error getting git log:\n{e.stderr}")