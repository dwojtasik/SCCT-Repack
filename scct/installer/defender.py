#!/usr/bin/env python3

"""
scct.installer.defender
~~~~~~~~~~~~~~~~~~~~~~~
Windows Security (Microsoft Defender) false positives on downloaded files.

Defender can block a downloaded file (Enhanced SCCT's .7z has been flagged): the
installer could still read it, but 7-Zip was refused with Windows' "the file
contains a virus" error. Such a failure is told apart by that error (code, or the
system's message text in a tool's output), or by the file being refused or gone.
With the user's consent, a temporary exclusion for the installer's work folder is
then added by an elevated PowerShell (one UAC prompt), kept while the file is
downloaded and installed again, and removed by the same PowerShell when the
installer is done with it (or after an hour). Windows Security applies a new
exclusion with a delay, so the PowerShell waits until it is listed.

:copyright: (c) 2026 by Dominik Wojtasik.
:license: MIT, see LICENSE for more details.
"""

from __future__ import annotations

import ctypes
import sys
import time
from pathlib import Path

ERROR_VIRUS_INFECTED = 225
ERROR_VIRUS_DELETED = 226

READY_TIMEOUT = 150  # seconds for the UAC prompt, Add-MpPreference and its taking effect
STOP_TIMEOUT = 30  # seconds for Remove-MpPreference

_SCRIPT = r"""param([string]$Path, [string]$Lock, [string]$Ready)
try {
    Add-MpPreference -ExclusionPath $Path -ErrorAction Stop
} catch {
    Set-Content -LiteralPath $Ready -Value ("error: " + $_.Exception.Message)
    exit 1
}
# Windows Security applies a new exclusion with a delay: wait until it lists it, and a bit more.
$deadline = (Get-Date).AddSeconds(20)
$seen = $false
while (-not $seen -and (Get-Date) -lt $deadline) {
    $seen = @((Get-MpPreference).ExclusionPath) -contains $Path
    if (-not $seen) { Start-Sleep -Milliseconds 500 }
}
Start-Sleep -Seconds 2
Set-Content -LiteralPath $Ready -Value $(if ($seen) { "ok" } else { "ok unconfirmed" })
$deadline = (Get-Date).AddMinutes(60)
while ((Test-Path -LiteralPath $Lock) -and ((Get-Date) -lt $deadline)) { Start-Sleep -Milliseconds 300 }
Remove-MpPreference -ExclusionPath $Path -ErrorAction SilentlyContinue
exit 0
"""


def _norm(text: str) -> str:
    return " ".join(text.lower().split()).rstrip(".")


_MESSAGES: list[str] | None = None


def virus_messages() -> list[str]:
    """Windows' own texts for the "contains a virus" errors, in the system language
    (what tools such as 7-Zip print), plus the English ones."""
    global _MESSAGES
    if _MESSAGES is None:
        msgs = ["operation did not complete successfully because the file contains a virus"]
        if sys.platform == "win32":
            buf = ctypes.create_unicode_buffer(1024)
            for code in (ERROR_VIRUS_INFECTED, ERROR_VIRUS_DELETED):
                # FORMAT_MESSAGE_FROM_SYSTEM | FORMAT_MESSAGE_IGNORE_INSERTS
                n = ctypes.windll.kernel32.FormatMessageW(0x1000 | 0x200, None, code, 0, buf, len(buf), None)
                if n:
                    msgs.append(_norm(buf.value)[:48])
        _MESSAGES = [m for m in msgs if m]
    return _MESSAGES


def is_virus_text(text: str) -> bool:
    """Output or message text that holds a "contains a virus" error."""
    t = _norm(text)
    return any(m in t for m in virus_messages())


def is_virus_error(exc: BaseException | None) -> bool:
    """True for "the file contains a virus" errors (also when wrapped in another error,
    or printed by 7-Zip)."""
    seen = 0
    while exc is not None and seen < 8:
        if getattr(exc, "winerror", None) in (ERROR_VIRUS_INFECTED, ERROR_VIRUS_DELETED):
            return True
        out = getattr(exc, "output", b"")
        texts = [str(exc)]
        if isinstance(out, bytes) and out:
            # a console tool prints in UTF-8, the OEM or the ANSI code page: try them all
            for codec in ("utf-8", "oem", "mbcs"):
                try:
                    texts.append(out.decode(codec, errors="replace"))
                except LookupError:
                    pass
        if any(is_virus_text(t) for t in texts):
            return True
        exc = exc.__cause__ or exc.__context__
        seen += 1
    return False


def is_blocked(path: Path) -> bool:
    """True when the antivirus refuses to open ``path`` (flagged as a threat)."""
    try:
        with open(path, "rb") as fh:
            fh.read(1)
    except OSError as exc:
        return getattr(exc, "winerror", None) in (ERROR_VIRUS_INFECTED, ERROR_VIRUS_DELETED)
    return False


class _SHELLEXECUTEINFOW(ctypes.Structure):
    _fields_ = [
        ("cbSize", ctypes.c_uint32),
        ("fMask", ctypes.c_ulong),
        ("hwnd", ctypes.c_void_p),
        ("lpVerb", ctypes.c_wchar_p),
        ("lpFile", ctypes.c_wchar_p),
        ("lpParameters", ctypes.c_wchar_p),
        ("lpDirectory", ctypes.c_wchar_p),
        ("nShow", ctypes.c_int),
        ("hInstApp", ctypes.c_void_p),
        ("lpIDList", ctypes.c_void_p),
        ("lpClass", ctypes.c_wchar_p),
        ("hkeyClass", ctypes.c_void_p),
        ("dwHotKey", ctypes.c_uint32),
        ("hIconOrMonitor", ctypes.c_void_p),
        ("hProcess", ctypes.c_void_p),
    ]


SEE_MASK_NOCLOSEPROCESS = 0x40
SEE_MASK_NO_CONSOLE = 0x8000
SW_HIDE = 0


class Exclusion:
    """A Windows Security exclusion for one folder, held until :meth:`remove`."""

    def __init__(self, folder: Path) -> None:
        self.folder = folder
        self.confirmed = False  # Windows Security listed the exclusion before it was used
        self.lock = folder / "defender_exclusion.lock"
        self.ready = folder / "defender_exclusion.ready"
        self.script = folder / "defender_exclusion.ps1"
        self._process = None

    def add(self) -> None:
        """Ask for elevation and add the exclusion. Raises RuntimeError with the reason."""
        if sys.platform != "win32":
            raise RuntimeError("Windows Security exclusions are only available on Windows")
        self.folder.mkdir(parents=True, exist_ok=True)
        self.script.write_text(_SCRIPT, encoding="utf-8")
        self.lock.write_text("held by the installer", encoding="utf-8")
        self.ready.unlink(missing_ok=True)
        params = (
            f'-NoProfile -NonInteractive -ExecutionPolicy Bypass -WindowStyle Hidden -File "{self.script}" '
            f'-Path "{self.folder}" -Lock "{self.lock}" -Ready "{self.ready}"'
        )
        info = _SHELLEXECUTEINFOW()
        info.cbSize = ctypes.sizeof(info)
        info.fMask = SEE_MASK_NOCLOSEPROCESS | SEE_MASK_NO_CONSOLE
        info.lpVerb = "runas"
        info.lpFile = "powershell.exe"
        info.lpParameters = params
        info.nShow = SW_HIDE
        if not ctypes.windll.shell32.ShellExecuteExW(ctypes.byref(info)):
            self._cleanup()
            raise RuntimeError("administrator permission was not given")
        self._process = info.hProcess
        deadline = time.monotonic() + READY_TIMEOUT
        while time.monotonic() < deadline:
            if self.ready.is_file():
                text = self.ready.read_text(encoding="utf-8", errors="replace").strip()
                if text.startswith("ok"):
                    self.confirmed = text == "ok"
                    return
                self.remove()
                raise RuntimeError(text.removeprefix("error:").strip() or "Add-MpPreference failed")
            if self._exited():
                self.remove()
                raise RuntimeError("PowerShell ended before the exclusion was added")
            time.sleep(0.2)
        self.remove()
        raise RuntimeError("no answer from PowerShell")

    def remove(self) -> None:
        """Let the elevated PowerShell remove the exclusion and wait for it."""
        self.lock.unlink(missing_ok=True)
        if self._process:
            ctypes.windll.kernel32.WaitForSingleObject(ctypes.c_void_p(self._process), STOP_TIMEOUT * 1000)
            ctypes.windll.kernel32.CloseHandle(ctypes.c_void_p(self._process))
            self._process = None
        self._cleanup()

    def _exited(self) -> bool:
        return bool(self._process) and ctypes.windll.kernel32.WaitForSingleObject(ctypes.c_void_p(self._process), 0) == 0

    def _cleanup(self) -> None:
        for p in (self.lock, self.ready, self.script):
            try:
                p.unlink(missing_ok=True)
            except OSError:
                pass
