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
WINDOW_W, WINDOW_H = 1120, 880  # window size (pixels)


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
        return [self.cell, self.size, self.disk, self.status]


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

        root.title(TITLE)
        width = min(WINDOW_W, int(root.winfo_screenwidth() * 0.92))
        height = min(WINDOW_H, int(root.winfo_screenheight() * 0.92))
        root.geometry(f"{width}x{height}")
        root.minsize(min(900, width), min(600, height))
        root.protocol("WM_DELETE_WINDOW", self.on_close)

        self.game_var = tk.StringVar()
        self.game_paths: dict[str, Path] = {}  # combobox text -> game folder
        self.all_var = tk.BooleanVar(value=False)
        self.quality_var = tk.StringVar(value=VIDEO_QUALITIES[0])   # the video packs shown (4K / 1080p)
        self.quality_touched = False
        self.quality_radios: list[ttk.Radiobutton] = []
        self.keep_var = tk.BooleanVar(value=keep_downloads)
        self._build()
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
        # Predefined list right away; sizes, versions and file names follow.
        self._show_catalog(initial_catalog())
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
        if info:
            self.game_info.pack(fill="x", padx=14, after=self.game_top)
        else:
            self.game_info.pack_forget()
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

    def _default_quality(self) -> bool:
        """Until the user picks one: the video quality installed before (else 4K). True when it changed."""
        if self.quality_touched or self.catalog is None or self.state is None:
            return False
        quality = self.catalog.installed_video_quality(self.state) or VIDEO_QUALITIES[0]
        if quality == self.quality_var.get():
            return False
        self.quality_var.set(quality)
        return True

    def _on_quality(self) -> None:
        """The other quality's video packs in place of these, each ticked as its namesake was."""
        self.quality_touched = True
        shown = self.quality_var.get()
        ticks = {video_pack(row.comp.key): row.var.get() for row in self.rows
                 if row.comp.group == GROUP_VIDEO and row.comp.quality != shown and row.touched}
        for row in self.rows:
            if row.comp.group == GROUP_VIDEO and row.comp.quality == shown and video_pack(row.comp.key) in ticks:
                row.var.set(ticks[video_pack(row.comp.key)])
                row.touched = True
        self._show_quality()
        self._update_summary()

    def _show_quality(self) -> None:
        """The chosen quality's video rows in their places, the other quality's taken out (both are
        built, each pair of packs in one grid row: switching only swaps them)."""
        for row in self.rows:
            if row.comp.group == GROUP_VIDEO:
                for w in row.widgets():
                    if self._shown(row.comp):
                        w.grid()
                    else:
                        w.grid_remove()

    def _shown(self, comp: Component) -> bool:
        return comp.group != GROUP_VIDEO or comp.quality == self.quality_var.get()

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
        self.quality_radios = []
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
            if group == GROUP_VIDEO:   # one quality's packs at a time
                for quality in VIDEO_QUALITIES:
                    radio = ttk.Radiobutton(
                        head, text=quality, value=quality, variable=self.quality_var, command=self._on_quality
                    )
                    radio.pack(side="left", padx=(16 if quality == VIDEO_QUALITIES[0] else 4, 0))
                    if self.runner is not None:
                        radio.state(["disabled"])
                    self.quality_radios.append(radio)
            r += 1
            first = r
            places: dict[str, int] = {}   # a video pack's grid row, the same for both qualities
            for comp in comps:
                if group == GROUP_VIDEO:
                    r = places.setdefault(video_pack(comp.key), first + len(places))
                var = tk.BooleanVar(value=kept.get(comp.key, comp.default))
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
                check.configure(command=lambda rw=row: self._on_check(rw))
                self.rows.append(row)
                r += 1
            if group == GROUP_VIDEO:
                r = first + len(places)
        self._show_quality()
        self.install_btn.configure(state="normal" if cat.loaded and self.runner is None else "disabled")
        self._update_summary()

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
            if not row.comp.available:
                row.var.set(False)
                row.check.state(["disabled"])
            row.status.configure(text=fit(row.comp.status, self.status_px))
            if reset_checks == "all" or (reset_checks and not row.touched):
                row.var.set(row.comp.default)
                row.touched = False if reset_checks == "all" else row.touched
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
        for radio in self.quality_radios:
            radio.state(["disabled"] if running else ["!disabled"])
        for row in self.rows:
            if row.comp.available:
                row.check.state(["disabled"] if running else ["!disabled"])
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
