#!/usr/bin/env python3

"""
scct.installer.locate
~~~~~~~~~~~~~~~~~~~~~
Find installed copies of Splinter Cell: Chaos Theory (Steam libraries,
Ubisoft Connect, the game's own registry keys and common folders).

:copyright: (c) 2026 by Dominik Wojtasik.
:license: MIT, see LICENSE for more details.
"""

from __future__ import annotations

import os
import re
import sys
from pathlib import Path

EXE_NAME = "splintercell3.exe"
STEAM_APP_ID = "13570"

if sys.platform == "win32":
    import winreg
else:  # pragma: no cover - the installer only runs on Windows
    winreg = None  # type: ignore[assignment]


def game_root_from_exe(exe: Path) -> Path | None:
    """Game directory for a ``...\\System\\splintercell3.exe`` path, else None."""
    exe = Path(exe)
    if exe.name.lower() != EXE_NAME or exe.parent.name.lower() != "system":
        return None
    return exe.parent.parent


def exe_of(root: Path) -> Path:
    """``<root>\\System\\splintercell3.exe``."""
    return Path(root) / "System" / EXE_NAME


def is_game_root(root: Path) -> bool:
    """True when ``root`` contains ``System\\splintercell3.exe``."""
    try:
        return exe_of(root).is_file()
    except OSError:
        return False


def _reg_values(hive, path: str, names: tuple[str, ...]) -> list[str]:
    out = []
    if winreg is None:
        return out
    for view in (winreg.KEY_WOW64_32KEY, winreg.KEY_WOW64_64KEY):
        try:
            with winreg.OpenKey(hive, path, 0, winreg.KEY_READ | view) as key:
                for name in names:
                    try:
                        val, _ = winreg.QueryValueEx(key, name)
                    except OSError:
                        continue
                    if isinstance(val, str) and val:
                        out.append(val)
        except OSError:
            continue
    return out


def _reg_subkeys(hive, path: str) -> list[str]:
    out = []
    if winreg is None:
        return out
    for view in (winreg.KEY_WOW64_32KEY, winreg.KEY_WOW64_64KEY):
        try:
            with winreg.OpenKey(hive, path, 0, winreg.KEY_READ | view) as key:
                i = 0
                while True:
                    try:
                        out.append(f"{path}\\{winreg.EnumKey(key, i)}")
                    except OSError:
                        break
                    i += 1
        except OSError:
            continue
    return out


def _candidate_from_value(val: str) -> Path:
    p = Path(val.strip().strip('"'))
    if p.suffix.lower() == ".exe":
        root = game_root_from_exe(p)
        return root if root is not None else p.parent
    return p


def _steam_libraries() -> list[Path]:
    roots: list[Path] = []
    if winreg is not None:
        roots += [Path(v) for v in _reg_values(winreg.HKEY_CURRENT_USER, r"Software\Valve\Steam", ("SteamPath",))]
        roots += [Path(v) for v in _reg_values(winreg.HKEY_LOCAL_MACHINE, r"SOFTWARE\Valve\Steam", ("InstallPath",))]
    for env in ("ProgramFiles(x86)", "ProgramFiles"):
        if os.environ.get(env):
            roots.append(Path(os.environ[env]) / "Steam")
    libs: list[Path] = []
    for steam in roots:
        libs.append(steam)
        vdf = steam / "steamapps" / "libraryfolders.vdf"
        try:
            text = vdf.read_text(encoding="utf-8", errors="replace")
        except OSError:
            continue
        for raw in re.findall(r'"path"\s+"([^"]+)"', text):
            libs.append(Path(raw.replace("\\\\", "\\")))
    return libs


def _steam_candidates() -> list[Path]:
    out: list[Path] = []
    for lib in _steam_libraries():
        apps = lib / "steamapps"
        manifest = apps / f"appmanifest_{STEAM_APP_ID}.acf"
        try:
            m = re.search(r'"installdir"\s+"([^"]+)"', manifest.read_text(encoding="utf-8", errors="replace"))
            if m:
                out.append(apps / "common" / m.group(1))
        except OSError:
            pass
        # Also catch renamed / copied installs in the library.
        try:
            for sub in (apps / "common").iterdir():
                if sub.is_dir():
                    out.append(sub)
        except OSError:
            pass
    return out


def _ubisoft_candidates() -> list[Path]:
    out: list[Path] = []
    if winreg is None:
        return out
    hklm = winreg.HKEY_LOCAL_MACHINE
    for key in _reg_subkeys(hklm, r"SOFTWARE\Ubisoft\Launcher\Installs"):
        out += [_candidate_from_value(v) for v in _reg_values(hklm, key, ("InstallDir",))]
    launcher = _reg_values(hklm, r"SOFTWARE\Ubisoft\Launcher", ("InstallDir",))
    for base in launcher + [
        os.path.join(os.environ.get("ProgramFiles(x86)", r"C:\Program Files (x86)"), "Ubisoft", "Ubisoft Game Launcher")
    ]:
        games = Path(base) / "games"
        try:
            out += [p for p in games.iterdir() if p.is_dir()]
        except OSError:
            pass
    return out


def _game_registry_candidates() -> list[Path]:
    out: list[Path] = []
    if winreg is None:
        return out
    for key in (
        r"SOFTWARE\Ubisoft\Tom Clancy's Splinter Cell Chaos Theory",
        r"SOFTWARE\Ubisoft\Splinter Cell Chaos Theory",
    ):
        for hive in (winreg.HKEY_LOCAL_MACHINE, winreg.HKEY_CURRENT_USER):
            out += [_candidate_from_value(v) for v in _reg_values(hive, key, ("InstallDir", "Product_Path", "Executable"))]
    return out


def _default_candidates() -> list[Path]:
    out: list[Path] = []
    for env in ("ProgramFiles(x86)", "ProgramFiles"):
        base = os.environ.get(env)
        if base:
            out.append(Path(base) / "Ubisoft" / "Tom Clancy's Splinter Cell Chaos Theory")
            out.append(Path(base) / "Ubisoft" / "Splinter Cell Chaos Theory")
    return out


def find_installs_labeled() -> list[tuple[Path, str]]:
    """Every game directory found, with where it was found, in order of preference:
    Steam, then Ubisoft Connect, then other installs (registry / default folders).

    Returns:
        list[tuple[Path, str]]: (game root, "Steam" | "Ubisoft Connect" | "Other").
    """
    seen: set[str] = set()
    found: list[tuple[Path, str]] = []
    for source, cands in (
        ("Steam", _steam_candidates()),
        ("Ubisoft Connect", _ubisoft_candidates()),
        ("Other", _game_registry_candidates() + _default_candidates()),
    ):
        for cand in cands:
            if not is_game_root(cand):
                continue
            try:
                key = os.path.normcase(str(cand.resolve()))
            except OSError:
                key = os.path.normcase(str(cand))
            if key in seen:
                continue
            seen.add(key)
            found.append((cand, source))
    return found


def find_installs() -> list[Path]:
    """Game directories found, Steam first, then Ubisoft Connect, then others."""
    return [p for p, _ in find_installs_labeled()]
