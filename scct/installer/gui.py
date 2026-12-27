#!/usr/bin/env python3

"""
scct.installer.gui
~~~~~~~~~~~~~~~~~~
Tkinter window of the installer: game folder, component checkboxes with
download sizes and install status, progress and log.

:copyright: (c) 2026 by Dominik Wojtasik.
:license: MIT, see LICENSE for more details.
"""

from __future__ import annotations

import ctypes
import os
import queue
import shutil
import subprocess
import sys
import threading
import time
import tkinter as tk
import webbrowser
from pathlib import Path
from tkinter import font as tkfont
from tkinter import filedialog, messagebox, ttk

from scct import __version__
from scct.installer import ENHANCED_REPO, LOG_FILE_NAME, REMASTER_REPO, repo_url
from scct.installer.components import (
    STATUS_SAMPLES,
    GROUP_ORDER,
    GROUP_TITLES,
    GROUP_VIDEO,
    VERSION_IN_LABEL,
    VIDEO_QUALITIES,
    Catalog,
    Component,
    RunOptions,
    Runner,
    apply_state,
    can_write,
    required_space,
    game_running,
    initial_catalog,
    load_remote,
    probe_sizes,
    video_pack,
    widescreen_fix_files,
)
from scct.installer.locate import EXE_NAME, find_installs_labeled, game_root_from_exe, is_game_root
from scct.installer.state import InstallState

TITLE = f"Splinter Cell Chaos Theory Remastered - Installer {__version__}"
IDLE_TEXT = "Waiting for install..."
WINDOW_W = 1120  # smallest window width (pixels); wider when the list needs it (_initial_size)


def fit(text: str, px: int = 0) -> str:
    """Shorten ``text`` to ``px`` pixels of the default font (0 = no limit)."""
    if not px:
        return text
    font = tkfont.nametofont("TkDefaultFont")
    if font.measure(text) <= px:
        return text
    while text and font.measure(text + "\u2026") > px:
        text = text[:-1]
    return text.rstrip() + "\u2026"


def fmt_size(n: int | None) -> str:
    """Human readable size (binary units)."""
    if n is None:
        return "?"
    for unit, div in (("GB", 1 << 30), ("MB", 1 << 20), ("KB", 1 << 10)):
        if n >= div:
            return f"{n / div:.2f} {unit}" if unit == "GB" else f"{n / div:.1f} {unit}"
    return f"{n} B"


def relaunch_as_admin(args: list[str]) -> bool:
    """Start this program again elevated (UAC prompt). True when it was started."""
    if sys.platform != "win32":
        return False
    if getattr(sys, "frozen", False):
        exe, params = sys.executable, args
    else:
        exe, params = sys.executable, [str(Path(sys.argv[0]).resolve())] + args
    line = subprocess.list2cmdline(params)
    rc = ctypes.windll.shell32.ShellExecuteW(None, "runas", exe, line, None, 1)
    return rc > 32


class ScrollFrame(ttk.Frame):
    """Vertically scrollable frame (component list)."""

    def __init__(self, master, **kw) -> None:
        super().__init__(master, **kw)
        self.canvas = tk.Canvas(self, highlightthickness=0, borderwidth=0)
        self.bar = ttk.Scrollbar(self, orient="vertical", command=self.canvas.yview)
        self.inner = ttk.Frame(self.canvas)
        self.inner.bind("<Configure>", self._inner_changed)
        self._win = self.canvas.create_window((0, 0), window=self.inner, anchor="nw")
        self.canvas.bind("<Configure>", lambda e: self.canvas.itemconfigure(self._win, width=e.width))
        self.canvas.configure(yscrollcommand=self.bar.set)
        self.canvas.pack(side="left", fill="both", expand=True)
        self.bar.pack(side="right", fill="y")
        self.canvas.bind_all("<MouseWheel>", self._wheel, add="+")

    def _inner_changed(self, _event=None) -> None:
        self.canvas.configure(scrollregion=self.canvas.bbox("all"))
        # Ask for the content's full height: the window gives the list that much and no
        # more (the log takes the rest), or less on a small window, and then it scrolls.
        height = self.inner.winfo_reqheight()
        if int(float(self.canvas.cget("height"))) != height:
            self.canvas.configure(height=height)

    def _wheel(self, event) -> None:
        widget = event.widget
        while widget is not None:
            if widget is self:
                self.canvas.yview_scroll(int(-event.delta / 120), "units")
                return
            widget = getattr(widget, "master", None)


class Row:
    """Widgets of one component."""

    def __init__(
        self, comp: Component, var: tk.BooleanVar, check: ttk.Checkbutton, size: ttk.Label, disk: ttk.Label, status: ttk.Label
    ):
        self.comp, self.var, self.check, self.size, self.disk, self.status = comp, var, check, size, disk, status
        self.touched = False  # the user changed the checkbox
        self.text: ttk.Label | None = None
        self.cell: ttk.Frame | None = None

    def widgets(self) -> list:
        """The widgets swapped with the other quality's (a video pack's cell is shared, never swapped)."""
        return [w for w in (self.cell, self.size, self.disk, self.status) if w is not None]


class InstallerApp:
    """Main window."""

    def __init__(self, root: tk.Tk, game: Path | None, source_dirs: list[Path], keep_downloads: bool) -> None:
        self.root = root
        self.source_dirs = source_dirs
        self.q: queue.Queue = queue.Queue()
        self.catalog: Catalog | None = None
        self.rows: list[Row] = []
        self.runner: Runner | None = None
        self.worker: threading.Thread | None = None
        self.state: InstallState | None = None
        self.log_fh = None
        self._last_prog = 0.0
        self.status_px = 0  # status column width, measured when the list is built
        self._fit_need = 0  # the list's width the window was last widened for
        self._fit_queued = False

        root.title(TITLE)
        root.protocol("WM_DELETE_WINDOW", self.on_close)

        self.game_var = tk.StringVar()
        self.game_paths: dict[str, Path] = {}  # combobox text -> game folder
        self.all_var = tk.BooleanVar(value=False)
        # Video packs: one line each with a checkbox per quality (4K / 1080p, at most one ticked); the
        # quality shown (its file name, sizes, status) is the one ticked, else the last one.
        # A pack with a newer version (MenuBg..._Updated.zip) has a "New" checkbox: the quality
        # checkboxes then stand for the newer packs.
        self.pack_quality: dict[str, tk.StringVar] = {}
        self.pack_new: dict[str, tk.BooleanVar] = {}
        self.pack_touched: set[str] = set()   # packs whose quality / version the user ticked
        self.pack_labels: dict[str, ttk.Label] = {}
        self.new_checks: list[ttk.Checkbutton] = []
        self.keep_var = tk.BooleanVar(value=keep_downloads)
        self._build()
        # The predefined list right away (sizes, versions and file names follow), and the window
        # sized for it before it shows.
        self._show_catalog(initial_catalog())
        self._initial_size()
        self.root.after(100, self._poll)
        self.root.after(50, lambda: self._init_game(game))

    # ------------------------------------------------------------ layout

    def _link(self, master, text: str, url: str) -> ttk.Label:
        """Clickable link label that opens ``url`` in the browser."""
        label = ttk.Label(master, text=text, foreground="#0a5fc4", cursor="hand2", font=self.link_font)
        label.bind("<Button-1>", lambda e: webbrowser.open(url))
        return label

    def _build(self) -> None:
        pad = {"padx": 8, "pady": 4}
        ttk.Style(self.root).configure("Row.TCheckbutton", padding=0)
        ttk.Style(self.root).configure("Row.TRadiobutton", padding=0)
        self.link_font = tkfont.nametofont("TkDefaultFont").copy()
        self.link_font.configure(underline=True)
        links = ttk.LabelFrame(self.root, text="Projects")
        links.pack(fill="x", **pad)
        for i, (name, repo) in enumerate((("SCCT-Repack", REMASTER_REPO), ("Enhanced SCCT", ENHANCED_REPO))):
            ttk.Label(links, text=f"{name}:").pack(side="left", padx=(6 if i == 0 else 28, 4), pady=2)
            self._link(links, repo_url(repo), repo_url(repo)).pack(side="left", pady=2)
        top = ttk.LabelFrame(self.root, text="Game folder")
        top.pack(fill="x", **pad)
        self.game_box = ttk.Combobox(top, textvariable=self.game_var, state="readonly")
        self.game_box.pack(side="left", fill="x", expand=True, padx=6, pady=6)
        self.game_box.bind("<<ComboboxSelected>>", lambda e: self._set_game(self.game_paths[self.game_var.get()]))
        ttk.Button(top, text=f"Browse for {EXE_NAME}...", command=self._browse).pack(side="right", padx=6)
        self.game_top = top
        # Previous-install line under the game folder; hidden when there is nothing to say.
        self.game_info = ttk.Label(self.root, text="", foreground="#555", wraplength=1080, justify="left")

        mid = ttk.Frame(self.root)
        self.list = ScrollFrame(mid)
        self.list.pack(fill="both", expand=True)

        bottom = ttk.Frame(self.root)
        self.summary = ttk.Label(bottom, text="", justify="left")
        self.summary.pack(side="left")
        self.keep_check = ttk.Checkbutton(
            bottom, text="Keep downloaded files", variable=self.keep_var, command=self._update_summary
        )
        self.keep_check.pack(side="right")
        self.all_check = ttk.Checkbutton(bottom, text="Select all", variable=self.all_var, command=self._toggle_all)
        self.all_check.pack(side="right", padx=(0, 16))

        # Step (left) and current file progress (right) share one line above the bar.
        prog = ttk.Frame(self.root)
        labels = ttk.Frame(prog)
        labels.pack(fill="x", pady=(0, 2))
        self.step_label = ttk.Label(labels, text=IDLE_TEXT)
        self.step_label.pack(side="left")
        self.prog_label = ttk.Label(labels, text="", foreground="#555")
        self.prog_label.pack(side="right")
        self.bar = ttk.Progressbar(prog, mode="determinate", maximum=1000)
        self.bar.pack(fill="x")

        logf = ttk.Frame(self.root)
        self.log_text = tk.Text(logf, height=5, wrap="word", state="disabled")
        sb = ttk.Scrollbar(logf, orient="vertical", command=self.log_text.yview)
        self.log_text.configure(yscrollcommand=sb.set)
        self.log_text.pack(side="left", fill="both", expand=True)
        sb.pack(side="right", fill="y")

        buttons = ttk.Frame(self.root)
        self.close_btn = ttk.Button(buttons, text="Close", command=self.on_close)
        self.close_btn.pack(side="right", padx=4)
        self.install_btn = ttk.Button(buttons, text="Install", command=self.on_install, state="disabled")
        self.install_btn.pack(side="right", padx=4)

        # Bottom parts are packed from the bottom up, so on a small window the component
        # list (scrollable, packed last) shrinks first and the log and buttons stay visible.
        # The list asks for its content's height; space beyond that goes to the log.
        buttons.pack(side="bottom", fill="x", **pad)
        # Same gap above and below the progress bar.
        logf.pack(side="bottom", fill="both", expand=True, padx=8, pady=(6, 0))
        prog.pack(side="bottom", fill="x", padx=8, pady=(6, 0))
        bottom.pack(side="bottom", fill="x", padx=8, pady=(2, 0))
        mid.pack(side="top", fill="both", padx=8, pady=(2, 0))

    # ------------------------------------------------------------ game folder

    def _add_game(self, root: Path, source: str, first: bool = False) -> str:
        """Add a game folder to the list (text "<folder>  [Steam]") and return its text."""
        for text, path in self.game_paths.items():
            if os.path.normcase(str(path)) == os.path.normcase(str(root)):
                return text
        text = f"{root}  [{source}]"
        self.game_paths[text] = root
        values = list(self.game_box["values"])
        values.insert(0 if first else len(values), text)
        self.game_box["values"] = values
        return text

    def _init_game(self, game: Path | None) -> None:
        installs = find_installs_labeled()  # Steam first, then Ubisoft Connect, then others
        for root, source in installs:
            self._add_game(root, source)
        chosen = None
        if game is not None:
            root = game_root_from_exe(game) if game.suffix.lower() == ".exe" else game
            if root is not None and is_game_root(root):
                self._add_game(root, "selected", first=True)
                chosen = root
        if chosen is None and installs:
            chosen = installs[0][0]
        if chosen is not None:
            self.log(f"found {len(installs)} game install(s)")
            self._set_game(chosen)
        else:
            self.log("game not found automatically")
            messagebox.showinfo(TITLE, f"Splinter Cell Chaos Theory was not found.\nPlease select {EXE_NAME} (in the game's System folder).")
            self._browse()
        self.log("reading file list (download server) and releases (GitHub) ...")
        threading.Thread(target=self._load_remote, daemon=True).start()

    def _browse(self) -> None:
        path = filedialog.askopenfilename(
            title=f"Select {EXE_NAME}",
            filetypes=[(EXE_NAME, EXE_NAME), ("Programs", "*.exe")],
        )
        if not path:
            return
        root = game_root_from_exe(Path(path))
        if root is None:
            messagebox.showerror(TITLE, f"Please select {EXE_NAME} inside the game's System folder.")
            return
        self._add_game(root, "selected", first=True)
        self._set_game(root)

    def _set_game(self, root: Path) -> None:
        for text, path in self.game_paths.items():
            if os.path.normcase(str(path)) == os.path.normcase(str(root)):
                self.game_var.set(text)
                break
        self.state = InstallState(root)
        info = []
        if self.state.exists:
            info.append(f"Previous install found ({self.state.last_install_text() or 'no history'})")
        elif self.state.load_error:
            info.append(f"install record unreadable: {self.state.load_error}")
        self.game_info.configure(text="\n".join(info))
        before = self.game_info.winfo_reqheight() if self.game_info.winfo_manager() else 0
        if info:
            self.game_info.pack(fill="x", padx=14, after=self.game_top)
        else:
            self.game_info.pack_forget()
        # The window grows / shrinks by that line, so the list keeps its height.
        self.root.update_idletasks()
        after = self.game_info.winfo_reqheight() if info else 0
        if after != before and self.root.state() == "normal":
            width, height = self.root.winfo_width(), self.root.winfo_height()
            self.root.geometry(f"{width}x{height + after - before}")
        if self.catalog is not None:
            apply_state(self.catalog, self.state)
            self._default_quality()
            self._show_quality()
            self._refresh_rows(reset_checks="all")

    def game_dir(self) -> Path | None:
        return self.game_paths.get(self.game_var.get())

    # ------------------------------------------------------------ catalog

    def _load_remote(self) -> None:
        assert self.catalog is not None
        cat = self.catalog
        try:
            added = load_remote(cat, lambda m: self.q.put(("log", m)))
        except Exception as exc:  # noqa: BLE001 - shown to the user
            self.q.put(("error", f"Cannot read the file lists: {exc}"))
            return
        self.q.put(("loaded", added))
        probe_sizes(cat, lambda c: self.q.put(("probe", c)))
        self.q.put(("probe_done",))

    def _pack_var(self, pack: str) -> tk.StringVar:
        var = self.pack_quality.get(pack)
        if var is None:
            var = self.pack_quality[pack] = tk.StringVar(value=VIDEO_QUALITIES[0])
        return var

    def _new_var(self, pack: str) -> tk.BooleanVar:
        var = self.pack_new.get(pack)
        if var is None:
            var = self.pack_new[pack] = tk.BooleanVar(value=True)
        return var

    def _default_quality(self) -> None:
        """Packs whose quality the user did not tick: the quality (and version) installed before
        (that pack's; the quality else the other packs'), else 4K and the newer version; only
        qualities the pack comes in."""
        if self.catalog is None:
            return
        overall = self.catalog.installed_video_quality(self.state) if self.state is not None else ""
        for pack, qualities in self.catalog.video_qualities().items():
            var = self._pack_var(pack)
            if pack in self.pack_touched and var.get() in qualities:
                continue
            mine = self.catalog.installed_pack_quality(self.state, pack) if self.state is not None else ""
            pick = next((q for q in (mine, overall, *VIDEO_QUALITIES) if q in qualities), "")
            if pick and pick != var.get():
                var.set(pick)
            new = self.catalog.installed_pack_new(self.state, pack) if self.state is not None else None
            self._new_var(pack).set(True if new is None else new)

    def _pack_rows(self, pack: str) -> list[Row]:
        return [row for row in self.rows if row.comp.group == GROUP_VIDEO and video_pack(row.comp.key) == pack]

    def _pick_pack(self, pack: str, comp: Component) -> None:
        """The pack's quality and version set to the component's."""
        self._pack_var(pack).set(comp.quality)
        self._new_var(pack).set(comp.new)

    def _one_quality(self) -> None:
        """At most one of a pack's packs ticked (the shown one when more are, e.g. ticked by
        default); the ticked one shown."""
        for pack in {video_pack(row.comp.key) for row in self.rows if row.comp.group == GROUP_VIDEO}:
            ticked = [row for row in self._pack_rows(pack) if row.var.get()]
            keep = next((row for row in ticked if self._shown(row.comp)), ticked[0] if ticked else None)
            for row in ticked:
                if row is not keep:
                    row.var.set(False)
            if keep is not None:
                self._pick_pack(pack, keep.comp)
        self._show_quality()

    def _on_video_check(self, row: Row) -> None:
        """A quality ticked: the pack's other packs unticked, this one's file shown."""
        pack = video_pack(row.comp.key)
        if row.var.get():
            self.pack_touched.add(pack)
            for other in self._pack_rows(pack):
                if other is not row and other.var.get():
                    other.var.set(False)
                    other.touched = True
            self._pick_pack(pack, row.comp)
            self._show_quality()
        self._on_check(row)

    def _on_new(self, pack: str) -> None:
        """The pack's "New" checkbox: the other version shown, ticked if the shown one was."""
        self.pack_touched.add(pack)
        was = next((row for row in self._pack_rows(pack) if row.var.get()), None)
        self._show_quality()
        if was is not None:
            now = next((row for row in self._pack_rows(pack) if self._shown(row.comp)), None)
            if now is not None and now is not was and now.comp.available:
                was.var.set(False)
                now.var.set(True)
                was.touched = now.touched = True
        self._update_summary()

    def _list_need(self) -> int:
        """Width the list needs with its longest names: every video pack's file names (any quality or
        version, not only the one shown) and the GitHub rows' names once their versions are known."""
        font = tkfont.nametofont("TkDefaultFont")
        inner = self.list.inner
        cols, rows = inner.grid_size()
        first = inner.grid_bbox(0, 0, 0, max(rows - 1, 0))[2] if rows else 0
        longest = 0
        for row in self.rows:
            if row.comp.group == GROUP_VIDEO:
                label = self.pack_labels.get(video_pack(row.comp.key))
                if label is None:
                    continue
                cell = label.master
                text = row.comp.label
            else:
                label, cell = row.text, row.cell
                if label is None or cell is None:
                    continue
                text = row.comp.label
                if row.comp.key in VERSION_IN_LABEL:   # "Enhanced SCCT v1.0.10 (Enhanced-SCCT-v1.0.10.7z)"
                    text = f"{row.comp.base_label} v00.00.00 ({row.comp.base_label.replace(' ', '-')}-v00.00.00.7z)"
            prefix = cell.winfo_reqwidth() - label.winfo_reqwidth()
            longest = max(longest, prefix + font.measure(text) + 4 + 22)   # + the cell's padx
        return inner.winfo_reqwidth() + max(0, longest - first)

    def _initial_size(self) -> None:
        """Window size, before it is shown: wide enough for the list's longest names, tall enough
        for the list down to the last section's title, its first line and half the next (the rest
        scrolls), and the log; within the screen, centred."""
        root = self.root
        root.update_idletasks()
        inner = self.list.inner
        full = inner.winfo_reqheight()
        shown = full
        last = [row for row in self.rows if row.comp.group == GROUP_ORDER[-1]]
        if len(last) >= 2:
            grid_row = int(last[1].size.grid_info()["row"])
            _, top, _, h = inner.grid_bbox(0, grid_row, 3, grid_row)
            shown = min(full, top + h // 2)
        self.list.canvas.configure(height=full)
        root.update_idletasks()
        need = self._list_need()
        self._fit_need = need
        width = max(WINDOW_W, root.winfo_reqwidth(), need + self.list.bar.winfo_reqwidth() + 2 * 8 + 8)
        height = root.winfo_reqheight() - (full - shown)
        sw, sh = root.winfo_screenwidth(), root.winfo_screenheight()
        width, height = min(width, int(sw * 0.96)), min(height, int(sh * 0.9))
        x, y = max(0, (sw - width) // 2), max(0, (sh - height) // 2 - 20)
        root.geometry(f"{width}x{height}+{x}+{y}")
        root.minsize(min(900, width), min(500, height))

    def _queue_fit(self) -> None:
        if not self._fit_queued:
            self._fit_queued = True
            self.root.after_idle(self._fit_width)

    def _fit_width(self) -> None:
        """The window widened (never narrowed) so the list's longest names show in full (font
        sizes follow the screen's scaling; the window's default size does not), within the screen.
        Only when the list needs more than it did, so a window made narrower by hand stays so."""
        self._fit_queued = False
        self.root.update_idletasks()
        need = self.list.inner.winfo_reqwidth()
        if need <= self._fit_need:   # (_initial_size allowed for the longest names)
            return
        self._fit_need = need
        missing = need - self.list.canvas.winfo_width()
        if missing <= 0:
            return
        screen = self.root.winfo_screenwidth()
        width = min(self.root.winfo_width() + missing + 8, int(screen * 0.96))
        x = max(0, min(self.root.winfo_x(), screen - width))
        self.root.geometry(f"{width}x{self.root.winfo_height()}+{x}+{self.root.winfo_y()}")

    def _show_quality(self) -> None:
        """Each pack's row of its quality and version in its place, the others taken out (all are
        built, a pack's rows in one grid row: switching only swaps them); the pack's checkboxes of
        that version shown, its name showing that file."""
        for row in self.rows:
            if row.comp.group == GROUP_VIDEO:
                shown = self._shown(row.comp)
                for w in row.widgets():
                    if shown:
                        w.grid()
                    else:
                        w.grid_remove()
                own_version = row.comp.new == self._version_shown(video_pack(row.comp.key), row.comp.quality)
                if own_version and not row.check.winfo_manager():
                    row.check.pack(side="left")
                elif not own_version and row.check.winfo_manager():
                    row.check.pack_forget()
                label = self.pack_labels.get(video_pack(row.comp.key))
                if shown and label is not None and label.cget("text") != row.comp.label:
                    label.configure(text=row.comp.label)
                    self._queue_fit()

    def _version_shown(self, pack: str, quality: str) -> bool:
        """The version shown of a pack's quality: the new one when ticked and there is one."""
        return self._new_var(pack).get() and any(
            row.comp.new and row.comp.quality == quality for row in self._pack_rows(pack))

    def _shown(self, comp: Component) -> bool:
        if comp.group != GROUP_VIDEO:
            return True
        pack = video_pack(comp.key)
        return comp.quality == self._pack_var(pack).get() and comp.new == self._version_shown(pack, comp.quality)

    def _show_catalog(self, cat: Catalog) -> None:
        """Build (or rebuild) the component rows; ticks the user changed are kept."""
        self.catalog = cat
        kept = {row.comp.key: row.var.get() for row in self.rows if row.touched}
        if self.state is not None:
            apply_state(cat, self.state)
        self._default_quality()
        inner = self.list.inner
        for child in inner.winfo_children():
            child.destroy()
        self.rows = []
        self.pack_labels = {}
        self.new_checks = []
        # The file column takes the free space; size and status columns have a fixed width,
        # the status one measured from the longest status text, so it ends at the right edge.
        # Status labels request no width, so status changes never move the columns.
        font = tkfont.nametofont("TkDefaultFont")
        texts = list(STATUS_SAMPLES) + ["Status"] + [c.status for c in cat.components if c.available]
        self.status_px = max(font.measure(t) for t in texts) + 12
        inner.columnconfigure(0, weight=1)
        inner.columnconfigure(1, minsize=110, weight=0)
        inner.columnconfigure(2, minsize=90, weight=0)
        inner.columnconfigure(3, minsize=self.status_px, weight=0)
        bold = ("Segoe UI", 9, "bold")
        heads = (("File", "w"), ("Download size", "e"), ("Disk size", "e"), ("Status", "w"))
        for col, (text, sticky) in enumerate(heads):
            padx = ((2, 4), (4, 4), (4, 4), (8, 0))[col]
            ttk.Label(inner, text=text, font=bold).grid(row=0, column=col, sticky=sticky, padx=padx, pady=(2, 0))
        ttk.Separator(inner, orient="horizontal").grid(row=1, column=0, columnspan=len(heads), sticky="we", pady=(2, 0))
        r = 2
        for group in GROUP_ORDER:
            comps = [c for c in cat.by_group(group) if not c.hidden]
            if not comps:
                continue
            head = ttk.Frame(inner)
            head.grid(row=r, column=0, columnspan=4, sticky="w", pady=(10 if r > 2 else 6, 2))
            ttk.Label(head, text=GROUP_TITLES[group], font=("Segoe UI", 10, "bold")).pack(side="left")
            r += 1
            first = r
            places: dict[str, int] = {}   # a video pack's grid row, the same for both qualities
            slots: dict[str, dict[str, ttk.Frame]] = {}   # a video pack's line: a place per quality's checkbox
            new_packs = cat.video_new_packs() if group == GROUP_VIDEO else set()
            new_gaps: list[ttk.Frame] = []
            for comp in comps:
                var = tk.BooleanVar(value=kept.get(comp.key, comp.default))
                if group == GROUP_VIDEO:
                    # One line per pack: [ ] 4K [ ] 1080p name, the name of the quality shown.
                    pack = video_pack(comp.key)
                    if pack not in places:
                        places[pack] = first + len(places)
                        cell = ttk.Frame(inner)
                        cell.grid(row=places[pack], column=0, sticky="w", padx=(18, 4))
                        slots[pack] = {}
                        for quality in VIDEO_QUALITIES:
                            slots[pack][quality] = ttk.Frame(cell)
                            slots[pack][quality].pack(side="left", padx=(0, 6))
                        if new_packs:   # "New": on the packs with a newer version, a gap on the others
                            slot = ttk.Frame(cell)
                            slot.pack(side="left", padx=(0, 6))
                            if pack in new_packs:
                                new = ttk.Checkbutton(slot, text="New", variable=self._new_var(pack), style="Row.TCheckbutton",
                                                      command=lambda p=pack: self._on_new(p))
                                new.pack(side="left")
                                if self.runner is not None:
                                    new.state(["disabled"])
                                self.new_checks.append(new)
                            else:
                                new_gaps.append(slot)
                        text = ttk.Label(cell, text=comp.label)
                        text.pack(side="left")
                        text.bind("<Button-1>", lambda e, p=pack: self._toggle_pack(p))
                        self.pack_labels[pack] = text
                    r = places[pack]
                    check = ttk.Checkbutton(slots[pack][comp.quality], text=comp.quality, variable=var,
                                            style="Row.TCheckbutton")   # packed by _show_quality
                    cell = text = None
                else:
                    # Checkbox + separate text label; clicking the text toggles the checkbox.
                    cell = ttk.Frame(inner)
                    cell.grid(row=r, column=0, sticky="w", padx=(18, 4))
                    check = ttk.Checkbutton(cell, variable=var, style="Row.TCheckbutton")
                    check.pack(side="left")
                    text = ttk.Label(cell, text=comp.label)
                    text.pack(side="left")
                    text.bind("<Button-1>", lambda e, c=check: c.invoke())
                size = ttk.Label(inner, text=fmt_size(comp.total_size) if comp.all_probed else "...", width=13, anchor="e")
                size.grid(row=r, column=1, sticky="e", padx=4)
                disk = ttk.Label(inner, text=self._disk_text(comp), width=11, anchor="e")
                disk.grid(row=r, column=2, sticky="e", padx=4)
                status = ttk.Label(inner, text=fit(comp.status, self.status_px), foreground="#555", width=1)
                status.grid(row=r, column=3, sticky="we", padx=(8, 0))
                if not comp.available:
                    check.state(["disabled"])
                row = Row(comp, var, check, size, disk, status)
                row.text, row.cell = text, cell
                row.touched = comp.key in kept
                if group == GROUP_VIDEO:
                    check.configure(command=lambda rw=row: self._on_video_check(rw))
                else:
                    check.configure(command=lambda rw=row: self._on_check(rw))
                self.rows.append(row)
                r += 1
            for pack_slots in slots.values():   # a quality the pack does not come in
                for slot_quality, slot in pack_slots.items():
                    if not slot.winfo_children():
                        ttk.Checkbutton(slot, text=slot_quality, style="Row.TCheckbutton", state="disabled").pack(side="left")
            if new_gaps:
                probe = ttk.Checkbutton(inner, text="New", style="Row.TCheckbutton")
                width = probe.winfo_reqwidth()
                probe.destroy()
                for gap in new_gaps:
                    gap.configure(width=width, height=1)
            if group == GROUP_VIDEO:
                r = first + len(places)
        self._one_quality()
        self.install_btn.configure(state="normal" if cat.loaded and self.runner is None else "disabled")
        self._update_summary()
        self._queue_fit()

    @staticmethod
    def _disk_text(comp: Component) -> str:
        """Disk size column: size after unpacking (files.json), "-" for nothing on disk."""
        if any(c.pending for c in comp.parts()):
            return "..."
        n = comp.disk_size
        if n is None:
            return "?"
        return fmt_size(n) if n else "-"

    def _on_check(self, row: Row) -> None:
        row.touched = True
        self._update_summary()

    def _toggle_pack(self, pack: str) -> None:
        """A video pack's name clicked: its shown quality's checkbox toggled."""
        for row in self._pack_rows(pack):
            if self._shown(row.comp) and row.comp.available and "disabled" not in row.check.state():
                row.check.invoke()
                return

    def _toggle_all(self) -> None:
        val = self.all_var.get()
        for row in self.rows:
            if row.comp.available and self._shown(row.comp):
                row.var.set(val)
                row.touched = True
        self._update_summary()

    def _refresh_rows(self, reset_checks: bool | str = False) -> None:
        """Update size / status labels; ``reset_checks`` = True (untouched rows) or "all"."""
        for row in self.rows:
            row.size.configure(text=fmt_size(row.comp.total_size) if row.comp.all_probed else "...")
            row.disk.configure(text=self._disk_text(row.comp))
            if row.text is not None and row.text.cget("text") != row.comp.label:
                row.text.configure(text=row.comp.label)
                self._queue_fit()
            if not row.comp.available:
                row.var.set(False)
                row.check.state(["disabled"])
            row.status.configure(text=fit(row.comp.status, self.status_px))
            if reset_checks == "all" or (reset_checks and not row.touched):
                row.var.set(row.comp.default)
                row.touched = False if reset_checks == "all" else row.touched
        self._one_quality()
        self._update_summary()

    def selected(self) -> list[Component]:
        """Components to install (tied parts included, up-to-date tied parts skipped)."""
        out: list[Component] = []
        for row in self.rows:
            if row.var.get() and row.comp.available and self._shown(row.comp):
                out += row.comp.to_install()
        return out

    def _apply_dependencies(self) -> None:
        """A checkbox that needs another part: without that part ticked (and not installed
        before) it is cleared and locked. UMD Remastered needs the large UMD patch (the patch
        alone is allowed); Localization needs the Remaster patch."""
        if self.runner is not None or self.catalog is None:
            return
        rows = {row.comp.key: row for row in self.rows}

        def _require(key: str, need: str, installed: bool, why: str) -> None:
            row, other = rows.get(key), rows.get(need)
            if row is None or not row.comp.available:
                return
            if (other is not None and other.var.get()) or installed:
                row.check.state(["!disabled"])
                row.status.configure(text=fit(row.comp.status, self.status_px))
            else:
                row.var.set(False)
                row.check.state(["disabled"])
                row.status.configure(text=fit(why, self.status_px))

        _require("umd", "patch_exe", self.catalog.exe_patched, "needs the large UMD patch ticked")
        _require("localization", "remaster", self.catalog.remaster_installed, "needs the Remaster patch ticked")

    def _update_summary(self) -> None:
        self._apply_dependencies()
        avail = [row for row in self.rows if row.comp.available and self._shown(row.comp)]
        self.all_var.set(bool(avail) and all(row.var.get() for row in avail))
        sel = self.selected()
        total = sum(c.size or 0 for c in sel)
        unknown = any(c.size is None for c in sel)
        disk = sum(c.unpacked_size or 0 for c in sel)
        disk_unknown = any(c.unpacked_size is None for c in sel)
        text = f"Selected: {len(sel)}  |  download {fmt_size(total)}{' +' if unknown else ''}"
        text += f"  |  on disk {fmt_size(disk)}{' +' if disk_unknown else ''}"
        # Second line, so the totals never run into the checkboxes on the right.
        text += f"\nSize required {fmt_size(required_space(sel, self.keep_var.get()))}{' +' if unknown or disk_unknown else ''}"
        gd = self.game_dir()
        if gd is not None and gd.exists():
            free = shutil.disk_usage(gd).free
            text += f"  |  free on {gd.drive or gd.anchor} {fmt_size(free)}"
        self.summary.configure(text=text)

    # ------------------------------------------------------------ install

    def on_install(self) -> None:
        gd = self.game_dir()
        if gd is None or not is_game_root(gd):
            messagebox.showerror(TITLE, f"Select the game first ({EXE_NAME}).")
            return
        sel = self.selected()
        if not sel:
            messagebox.showinfo(TITLE, "Nothing selected.")
            return
        if game_running(gd):
            messagebox.showerror(TITLE, "The game is running. Close it and try again.")
            return
        if not can_write(gd):
            if messagebox.askyesno(TITLE, "The game folder needs administrator rights to be changed.\n\nRestart the installer as administrator?"):
                args = ["--game", str(gd)] + [a for d in self.source_dirs for a in ("--source-dir", str(d))]
                if self.keep_var.get():
                    args.append("--keep-downloads")
                if relaunch_as_admin(args):
                    self.root.destroy()
            return
        assert self.state is not None
        remove: list[Path] = []
        if any(c.key in ("enhanced", "remaster") for c in sel):
            found = widescreen_fix_files(gd)
            if found and self._widescreen_fix_prompt(gd, found):
                remove = found
        need = required_space(sel, self.keep_var.get())
        free = shutil.disk_usage(gd).free
        if need > free and not messagebox.askyesno(
            TITLE, f"About {fmt_size(need)} of free space may be needed, {fmt_size(free)} is free on that drive.\n\nContinue anyway?"
        ):
            return
        self._set_running(True)
        self._open_log(gd)
        self.log(f"installing into {gd}")
        self.runner = Runner(
            gd,
            self.state,
            log=lambda m: self.q.put(("log", m)),
            progress=self._progress_cb,
            step=lambda i, n, label: self.q.put(("step", i, n, label)),
            options=RunOptions(keep_downloads=self.keep_var.get(), source_dirs=self.source_dirs, remove_files=remove),
            ask=self._ask_cb,
        )
        runner = self.runner
        self.worker = threading.Thread(target=lambda: self.q.put(("done",) + runner.run(sel)), daemon=True)
        self.worker.start()

    def _widescreen_fix_prompt(self, gd: Path, found: list[Path]) -> bool:
        """ThirteenAG's Widescreen Fix found in the game: remove its files first?"""
        system = gd / "System"
        names = ", ".join(str(f.relative_to(system)) for f in found)
        return messagebox.askyesno(
            f"{TITLE} - Widescreen Fix",
            "Detected installed Widescreen Fix files. They are NOT compatible with Enhanced SCCT "
            "and can break some features within Remaster patch.\n\n"
            f"Found files: {names}\n\n"
            "Do you want to remove them first?",
            icon="warning",
            parent=self.root,
        )

    def _ask_cb(self, title: str, text: str) -> bool:
        """Yes / no question from the worker thread, answered on the GUI thread."""
        answered = threading.Event()
        box: dict = {}
        self.q.put(("ask", title, text, answered, box))
        answered.wait()
        return bool(box.get("yes"))

    def _progress_cb(self, label: str, done: int, total: int | None) -> None:
        now = time.monotonic()
        if total is not None and done < total and now - self._last_prog < 0.15:
            return
        self._last_prog = now
        self.q.put(("progress", label, done, total))

    def _set_running(self, running: bool) -> None:
        state = "disabled" if running else "normal"
        self.install_btn.configure(state=state)
        self.game_box.configure(state="disabled" if running else "readonly")
        self.all_check.state(["disabled"] if running else ["!disabled"])
        self.keep_check.state(["disabled"] if running else ["!disabled"])
        for row in self.rows:
            if row.comp.available:
                row.check.state(["disabled"] if running else ["!disabled"])
        for check in self.new_checks:
            check.state(["disabled"] if running else ["!disabled"])
        self.close_btn.configure(text="Cancel" if running else "Close", state="normal")
        if not running:
            self._update_summary()

    def _finish(self, installed: list[str], failed: list[str]) -> None:
        self._set_running(False)
        self.runner = None
        self.bar.stop()
        self.bar.configure(mode="determinate", value=0)
        self.prog_label.configure(text="")
        if self.state is not None and self.catalog is not None:
            gd = self.game_dir()
            if gd is not None:
                self._set_game(gd)
        if failed:
            self.step_label.configure(text=f"Finished with problems: {len(failed)} failed")
            messagebox.showwarning(TITLE, "Not installed:\n- " + "\n- ".join(failed) + "\n\nSee the log for details.")
        else:
            self.step_label.configure(text=f"Finished: {len(installed)} installed")
            messagebox.showinfo(TITLE, "Installation finished." if installed else "Nothing was installed.")
        if self.log_fh:
            self.log_fh.close()
            self.log_fh = None

    # ------------------------------------------------------------ log / queue

    def _open_log(self, gd: Path) -> None:
        try:
            self.log_fh = open(gd / LOG_FILE_NAME, "a", encoding="utf-8")
            self.log_fh.write(f"\n==== {time.strftime('%Y-%m-%d %H:%M:%S')} installer {__version__}\n")
        except OSError:
            self.log_fh = None

    def log(self, msg: str) -> None:
        self.log_text.configure(state="normal")
        self.log_text.insert("end", msg + "\n")
        self.log_text.see("end")
        self.log_text.configure(state="disabled")
        if self.log_fh:
            self.log_fh.write(msg + "\n")
            self.log_fh.flush()

    def _poll(self) -> None:
        try:
            while True:
                msg = self.q.get_nowait()
                kind = msg[0]
                if kind == "log":
                    self.log(msg[1])
                elif kind == "loaded":
                    assert self.catalog is not None
                    for err in self.catalog.errors:
                        self.log(f"WARNING: {err}")
                    if msg[1]:  # files.json listed files that are not predefined: rebuild rows
                        self._show_catalog(self.catalog)
                    else:
                        if self.state is not None:
                            apply_state(self.catalog, self.state)
                        self._refresh_rows(reset_checks=True)
                    if self.runner is None:
                        self.install_btn.configure(state="normal")
                elif kind == "probe":
                    if self.state is not None and self.catalog is not None:
                        apply_state(self.catalog, self.state)
                    self._refresh_rows()
                elif kind == "probe_done":
                    if self.state is not None and self.catalog is not None:
                        apply_state(self.catalog, self.state)
                    self._refresh_rows(reset_checks=True)
                elif kind == "progress":
                    _, label, done, total = msg
                    if total:
                        self.bar.stop()
                        self.bar.configure(mode="determinate", value=int(done * 1000 / total))
                        self.prog_label.configure(text=f"{label}: {fmt_size(done)} / {fmt_size(total)}" if total > 100 else f"{label}: {done}%")
                    else:
                        self.bar.configure(mode="indeterminate")
                        self.bar.start(15)
                        self.prog_label.configure(text=f"{label} {fmt_size(done) if done else ''}")
                elif kind == "step":
                    _, i, n, label = msg
                    if label:
                        self.step_label.configure(text=f"Step {i + 1} of {n}: {label}")
                elif kind == "done":
                    self._finish(msg[1], msg[2])
                elif kind == "error":
                    self.log(f"ERROR: {msg[1]}")
                    messagebox.showerror(TITLE, msg[1])
                elif kind == "ask":
                    _, title, text, answered, box = msg
                    try:
                        box["yes"] = messagebox.askyesno(f"{TITLE} - {title}", text, icon="warning", parent=self.root)
                    finally:
                        answered.set()
        except queue.Empty:
            pass
        self.root.after(100, self._poll)

    def on_close(self) -> None:
        if self.runner is not None:
            if messagebox.askyesno(TITLE, "Cancel the installation?\nFinished parts are kept; downloads resume on the next run."):
                self.runner.cancel.set()
                self.close_btn.configure(state="disabled")
            return
        self.root.destroy()


def run_gui(game: Path | None, source_dirs: list[Path], keep_downloads: bool) -> None:
    """Open the installer window."""
    if sys.platform == "win32":
        try:
            ctypes.windll.shcore.SetProcessDpiAwareness(1)
        except (OSError, AttributeError):
            pass
    root = tk.Tk()
    try:
        ttk.Style(root).theme_use("vista" if sys.platform == "win32" else "clam")
    except tk.TclError:
        pass
    InstallerApp(root, game, source_dirs, keep_downloads)
    root.mainloop()
