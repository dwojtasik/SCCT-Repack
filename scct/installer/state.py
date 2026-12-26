#!/usr/bin/env python3

"""
scct.installer.state
~~~~~~~~~~~~~~~~~~~~
Install record kept in the game directory (``SCCT_Remaster_Install.json``)
plus detection of parts installed without the installer.

:copyright: (c) 2026 by Dominik Wojtasik.
:license: MIT, see LICENSE for more details.
"""

from __future__ import annotations

import ctypes
import json
import os
import sys
from datetime import datetime, timezone
from pathlib import Path
from typing import Any

from scct import __version__
from scct.installer import STATE_FILE_NAME

STATE_SCHEMA = 1
HISTORY_LIMIT = 50


def now_iso() -> str:
    """Current UTC time, ISO 8601 (seconds)."""
    return datetime.now(timezone.utc).replace(microsecond=0).isoformat()


class InstallState:
    """Read / update / write the install record.

    Layout::

        {
          "schema": 1,
          "installer_version": "2.0.0",
          "game_dir": "D:\\\\Games\\\\...",
          "updated_at": "...",
          "components": {
            "<key>": {"label": ..., "version": ..., "source": ..., "size": ...,
                      "installed_at": ..., "files": ["System/..."]}
          },
          "history": [{"date": ..., "installer_version": ..., "installed": [...], "failed": [...]}]
        }
    """

    def __init__(self, game_dir: Path) -> None:
        self.game_dir = Path(game_dir)
        self.path = self.game_dir / STATE_FILE_NAME
        self.data: dict[str, Any] = {"schema": STATE_SCHEMA, "components": {}, "history": []}
        self.load_error = ""
        if self.path.is_file():
            try:
                loaded = json.loads(self.path.read_text(encoding="utf-8"))
                if isinstance(loaded, dict):
                    self.data.update(loaded)
                    self.data.setdefault("components", {})
                    self.data.setdefault("history", [])
            except (OSError, ValueError) as exc:
                self.load_error = str(exc)

    @property
    def exists(self) -> bool:
        return self.path.is_file()

    @property
    def components(self) -> dict[str, dict[str, Any]]:
        return self.data["components"]

    def get(self, key: str) -> dict[str, Any] | None:
        return self.components.get(key)

    def record(self, key: str, info: dict[str, Any]) -> None:
        """Store a finished component and write the file right away."""
        entry = dict(info)
        entry["installed_at"] = now_iso()
        self.components[key] = entry
        self.save()

    def forget(self, key: str) -> None:
        """Drop a component's record (its files were replaced) and write the file right away."""
        if self.components.pop(key, None) is not None:
            self.save()

    def add_history(self, installed: list[str], failed: list[str]) -> None:
        self.data["history"].append(
            {"date": now_iso(), "installer_version": __version__, "installed": installed, "failed": failed}
        )
        self.data["history"] = self.data["history"][-HISTORY_LIMIT:]
        self.save()

    def save(self) -> None:
        self.data["schema"] = STATE_SCHEMA
        self.data["installer_version"] = __version__
        self.data["game_dir"] = str(self.game_dir)
        self.data["updated_at"] = now_iso()
        tmp = self.path.with_name(self.path.name + ".tmp")
        tmp.write_text(json.dumps(self.data, indent=2, ensure_ascii=False), encoding="utf-8")
        os.replace(tmp, self.path)

    def last_install_text(self) -> str:
        """One line describing the previous run, for the window."""
        hist = self.data.get("history") or []
        if not hist:
            return ""
        last = hist[-1]
        when = str(last.get("date", ""))[:16].replace("T", " ")
        return f"last run {when} UTC (installer {last.get('installer_version', '?')})"


def file_version(path: Path) -> str:
    """Windows file version resource (``2.0.0.0``) or "" when unavailable."""
    if sys.platform != "win32" or not path.is_file():
        return ""
    try:
        ver = ctypes.windll.version
        size = ver.GetFileVersionInfoSizeW(str(path), None)
        if not size:
            return ""
        buf = ctypes.create_string_buffer(size)
        if not ver.GetFileVersionInfoW(str(path), 0, size, buf):
            return ""
        ptr = ctypes.c_void_p()
        length = ctypes.c_uint()
        if not ver.VerQueryValueW(buf, "\\", ctypes.byref(ptr), ctypes.byref(length)) or not length.value:
            return ""

        class VSFixed(ctypes.Structure):
            _fields_ = [(n, ctypes.c_uint32) for n in (
                "sig", "struc", "ms", "ls", "pms", "pls", "mask", "flags", "os", "type", "sub", "dms", "dls")]

        fixed = ctypes.cast(ptr, ctypes.POINTER(VSFixed)).contents
        return f"{fixed.ms >> 16}.{fixed.ms & 0xFFFF}.{fixed.ls >> 16}.{fixed.ls & 0xFFFF}"
    except (OSError, AttributeError, ValueError):
        return ""


def short_version(ver: str) -> str:
    """``2.0.0.0`` -> ``2.0.0``."""
    parts = ver.split(".")
    while len(parts) > 3 and parts[-1] == "0":
        parts.pop()
    return ".".join(parts)


def remaster_dll_version(game_dir: Path) -> str:
    """Version of the installed remaster DLL (``System\\AVIFIL32.dll``), "" when absent."""
    dll = Path(game_dir) / "System" / "AVIFIL32.dll"
    if not dll.is_file():
        return ""
    ver = file_version(dll)
    return short_version(ver) if ver else "?"


def detect_existing(game_dir: Path) -> set[str]:
    """Component keys whose files are on disk (installed with or without this installer).

    The EXE patch is not listed: it is checked in splintercell3.exe itself.
    """
    system = Path(game_dir) / "System"
    found: set[str] = set()
    if (system / "plugins" / "EnhancedSCCT.asi").is_file():
        found.add("enhanced")
    if (system / "AVIFIL32.dll").is_file():
        found.add("remaster")
    if (system / "Localization" / "Transcripts").is_dir():
        found.add("localization")
    umd = system / "dynamic-pc.umd"
    try:
        if umd.is_file() and umd.stat().st_size > (2 << 30):
            found.add("umd")
    except OSError:
        pass
    return found
