#!/usr/bin/env python3

"""
scct.installer.archive
~~~~~~~~~~~~~~~~~~~~~~
Unpack ``.zip`` (stdlib, ZIP64) and ``.7z`` (bundled ``7zr.exe``, needed for
BCJ2 archives such as Enhanced SCCT releases) into the game directory.
Zips that Python cannot read (Deflate64 from Windows Explorer) go through
an installed 7-Zip when there is one (``7zr.exe`` reads .7z only).

Archives may hold the game layout directly (``System\\...``, ``Data\\...``) or
wrapped in one top folder; the wrapper is stripped.

:copyright: (c) 2026 by Dominik Wojtasik.
:license: MIT, see LICENSE for more details.
"""

from __future__ import annotations

import os
import re
import shutil
import stat
import subprocess
import sys
import threading
import zipfile
from pathlib import Path, PurePosixPath
from typing import Callable

from scct.installer.net import Cancelled

GAME_TOP_DIRS = {"system", "data", "versus", "utils", "register", "directx9c"}
CREATE_NO_WINDOW = 0x08000000
COPY_CHUNK = 1 << 20
ZIP_METHODS = {
    zipfile.ZIP_STORED: "store",
    zipfile.ZIP_DEFLATED: "deflate",
    zipfile.ZIP_BZIP2: "bzip2",
    zipfile.ZIP_LZMA: "lzma",
}

ProgressFn = Callable[[int, int], None]


class ArchiveError(RuntimeError):
    """Raised when an archive cannot be unpacked (``output``: 7-Zip's raw console output)."""

    def __init__(self, message: str, output: bytes = b"") -> None:
        super().__init__(message)
        self.output = output


def decode_console(raw: bytes) -> str:
    """Console output of a tool: UTF-8, else the OEM code page (Windows), else Latin-1."""
    try:
        return raw.decode("utf-8")
    except UnicodeDecodeError:
        pass
    for codec in ("oem", "mbcs"):
        try:
            return raw.decode(codec)
        except (LookupError, UnicodeDecodeError):
            continue
    return raw.decode("latin-1")


def _safe_parts(name: str) -> tuple[str, ...] | None:
    """Archive member name split into safe path parts (None for unsafe names)."""
    parts = tuple(p for p in PurePosixPath(name.replace("\\", "/")).parts if p not in ("", "."))
    if not parts or parts[0].endswith(":") or parts[0] == "/" or ".." in parts:
        return None
    return parts


def strip_prefix(names: list[str]) -> int:
    """Number of leading folders to drop so the game layout lands in the game directory.

    A single wrapper folder (``Pack/System/...``) is dropped; archives that
    already start with ``System/`` / ``Data/`` or hold loose files keep their layout.
    """
    parts = [p for p in (_safe_parts(n) for n in names if not n.endswith(("/", "\\"))) if p]
    tops = {p[0].lower() for p in parts}
    if len(tops) != 1:
        return 0
    top = next(iter(tops))
    if top in GAME_TOP_DIRS:
        return 0
    if all(len(p) > 1 for p in parts) and any(len(p) > 2 or p[1].lower() in GAME_TOP_DIRS for p in parts):
        return 1
    return 0


def map_loose(parts: tuple[str, ...], loose_dir: str) -> tuple[str, ...]:
    """Put members that are not inside a game folder under ``loose_dir`` (``Data/Videos``)."""
    if not loose_dir or not parts or parts[0].lower() in GAME_TOP_DIRS:
        return parts
    base = tuple(loose_dir.split("/"))
    if len(parts) > 1 and parts[0].lower() == base[-1].lower():
        parts = parts[1:]  # "Videos/x.bik" -> "Data/Videos/x.bik"
    return base + parts


def make_writable(path: Path) -> None:
    """Clear the read-only attribute so an existing file can be replaced."""
    try:
        mode = path.stat().st_mode
        if not mode & stat.S_IWRITE:
            os.chmod(path, mode | stat.S_IWRITE)
    except OSError:
        pass


def zip_unpacked_size(archive: Path) -> int:
    """Sum of the uncompressed sizes in a zip."""
    with zipfile.ZipFile(archive) as zf:
        return sum(i.file_size for i in zf.infolist() if not i.is_dir())


def extract_zip(
    archive: Path,
    dest: Path,
    progress: ProgressFn | None = None,
    cancel: threading.Event | None = None,
    loose_dir: str = "",
    staging: Path | None = None,
) -> list[str]:
    """Unpack a zip into ``dest`` (overwriting), return the written relative paths.

    Args:
        archive (Path): ``.zip`` file.
        dest (Path): Game directory.
        progress (ProgressFn | None): (bytes unpacked, total bytes).
        cancel (threading.Event | None): Cancel flag.
        loose_dir (str): Folder (``Data/Videos``) for members that are not inside
            a game folder (``System``, ``Data``, ...); empty keeps them in ``dest``.
        staging (Path | None): Work folder for the 7-Zip fallback (default ``dest/_unzip``).
    """
    written: list[str] = []
    try:
        zf = zipfile.ZipFile(archive)
    except (zipfile.BadZipFile, OSError) as exc:
        raise ArchiveError(f"{archive.name}: not a valid zip ({exc})") from exc
    with zf:
        infos = zf.infolist()
        bad = {i.compress_type for i in infos if i.compress_type not in ZIP_METHODS}
        if bad:
            if find_7z(zip_capable=True) is None:
                raise ArchiveError(
                    f"{archive.name}: zip compression method {sorted(bad)} (9 = Deflate64) is not supported; "
                    "pack it with Store or Deflate, or install 7-Zip"
                )
            zf.close()
            return extract_7z(
                archive, dest, staging or dest / "_unzip", progress, cancel, loose_dir=loose_dir, zip_capable=True
            )
        drop = strip_prefix([i.filename for i in infos])
        total = sum(i.file_size for i in infos if not i.is_dir()) or 1
        done = 0
        for info in infos:
            parts = _safe_parts(info.filename)
            if parts is None:
                raise ArchiveError(f"{archive.name}: unsafe path in archive: {info.filename}")
            parts = parts[drop:]
            if not parts:
                continue
            parts = map_loose(parts, loose_dir)
            target = dest.joinpath(*parts)
            if info.is_dir():
                target.mkdir(parents=True, exist_ok=True)
                continue
            target.parent.mkdir(parents=True, exist_ok=True)
            if target.exists():
                make_writable(target)
            tmp = target.with_name(target.name + ".rmtmp")
            with zf.open(info) as src, open(tmp, "wb") as out:
                while True:
                    if cancel is not None and cancel.is_set():
                        out.close()
                        tmp.unlink(missing_ok=True)
                        raise Cancelled()
                    buf = src.read(COPY_CHUNK)
                    if not buf:
                        break
                    out.write(buf)
                    done += len(buf)
                    if progress:
                        progress(done, total)
            os.replace(tmp, target)
            written.append("/".join(parts))
    return written


def find_7z(bundled_dir: Path | None = None, zip_capable: bool = False) -> Path | None:
    """7-Zip bundled with the installer (``7zr.exe``) or installed on the PC.

    With ``zip_capable`` only a full 7-Zip (``7z.exe`` / ``7za.exe``) is returned.
    """
    cands: list[Path] = []
    base = Path(getattr(sys, "_MEIPASS", "")) if getattr(sys, "frozen", False) else None
    for d in (bundled_dir, base, Path(__file__).resolve().parents[2] / "vendor"):
        if d:
            cands += [d / "7za.exe", d / "7z.exe", d / "7zr.exe"]
    for env in ("ProgramFiles", "ProgramFiles(x86)", "ProgramW6432"):
        if os.environ.get(env):
            cands.append(Path(os.environ[env]) / "7-Zip" / "7z.exe")
    which = shutil.which("7za") or shutil.which("7z") or shutil.which("7zr")
    if which:
        cands.append(Path(which))
    for c in cands:
        if zip_capable and c.name.lower() == "7zr.exe":
            continue
        if c.is_file():
            return c
    return None


def extract_7z(
    archive: Path,
    dest: Path,
    staging: Path,
    progress: ProgressFn | None = None,
    cancel: threading.Event | None = None,
    keep_existing: Callable[[str], bool] | None = None,
    log: Callable[[str], None] | None = None,
    loose_dir: str = "",
    zip_capable: bool = False,
) -> list[str]:
    """Unpack an archive (7z, or zip that Python cannot read) into ``staging``
    with 7-Zip, then move it into ``dest``.

    Args:
        archive (Path): ``.7z`` file.
        dest (Path): Game directory.
        staging (Path): Empty work folder on the same drive (removed afterwards).
        progress (ProgressFn | None): (percent done, 100).
        cancel (threading.Event | None): Cancel flag.
        keep_existing (Callable[[str], bool] | None): For relative paths that
            should get a ``.bak`` copy of the existing file before overwriting.
        log (Callable[[str], None] | None): Message sink.
        loose_dir (str): See :func:`extract_zip`.
        zip_capable (bool): Archive is a zip (needs a full 7-Zip, not ``7zr.exe``).

    Returns:
        list[str]: Written relative paths.
    """
    exe = find_7z(zip_capable=zip_capable)
    if exe is None:
        raise ArchiveError("7-Zip (7zr.exe) not found; it is needed to unpack .7z archives")
    if staging.exists():
        shutil.rmtree(staging, ignore_errors=True)
    staging.mkdir(parents=True)
    cmd = [str(exe), "x", "-y", "-bsp1", "-bso0", "-bse1", f"-o{staging}", str(archive)]
    flags = CREATE_NO_WINDOW if sys.platform == "win32" else 0
    proc = subprocess.Popen(cmd, stdout=subprocess.PIPE, stderr=subprocess.STDOUT, stdin=subprocess.DEVNULL, creationflags=flags)
    tail = b""
    out_text = []
    assert proc.stdout is not None
    while True:
        if cancel is not None and cancel.is_set():
            proc.kill()
            proc.wait()
            shutil.rmtree(staging, ignore_errors=True)
            raise Cancelled()
        chunk = proc.stdout.read1(4096) if hasattr(proc.stdout, "read1") else proc.stdout.read(64)
        if not chunk:
            break
        tail = (tail + chunk)[-256:]
        out_text.append(chunk)
        pct = re.findall(rb"(\d{1,3})%", tail)
        if pct and progress:
            progress(min(int(pct[-1]), 100), 100)
    code = proc.wait()
    if code != 0:
        raw = b"".join(out_text)
        msg = decode_console(raw).replace("\b", "").strip()
        shutil.rmtree(staging, ignore_errors=True)
        raise ArchiveError(f"{archive.name}: 7-Zip failed (exit {code}): {msg[-400:]}", raw)
    # Move the unpacked tree into the game directory.
    files = [p for p in staging.rglob("*") if p.is_file()]
    rels = [p.relative_to(staging).as_posix() for p in files]
    drop = strip_prefix(rels)
    written: list[str] = []
    for src, rel in zip(files, rels):
        parts = map_loose(tuple(rel.split("/")[drop:]), loose_dir)
        if not parts:
            continue
        rel_out = "/".join(parts)
        target = dest.joinpath(*parts)
        target.parent.mkdir(parents=True, exist_ok=True)
        if target.exists():
            make_writable(target)
            if keep_existing is not None and keep_existing(rel_out):
                bak = target.with_name(target.name + ".bak")
                shutil.copy2(target, bak)
                if log:
                    log(f"kept a copy of your {rel_out} as {bak.name}")
        os.replace(src, target)
        written.append(rel_out)
    shutil.rmtree(staging, ignore_errors=True)
    return written
