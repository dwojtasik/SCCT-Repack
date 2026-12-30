#!/usr/bin/env python3

"""
scct
~~~~
Shared helpers for SCCT UMD, Unreal package, and DARE audio roundtrips.
:copyright: (c) 2026 by Dominik Wojtasik.
:license: MIT, see LICENSE for more details.
"""

import sys

__version__ = "2.2.1"


def _wine_copy2() -> None:
    """On Wine, shutil.copy2 copies the file itself: Python 3.13 calls CopyFile2 for it, which
    Wine 9.0 does not have (the program is ended: "Unimplemented function KERNEL32.dll.CopyFile2")."""
    try:
        import ctypes
        import _winapi

        if hasattr(_winapi, "CopyFile2") and hasattr(ctypes.WinDLL("ntdll"), "wine_get_version"):
            del _winapi.CopyFile2
    except (ImportError, OSError, AttributeError):
        pass


if sys.platform == "win32":
    _wine_copy2()
