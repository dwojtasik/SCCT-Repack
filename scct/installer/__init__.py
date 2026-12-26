#!/usr/bin/env python3

"""
scct.installer
~~~~~~~~~~~~~~
Single-file installer for Splinter Cell: Chaos Theory Remastered.

Finds the game, then downloads and installs Enhanced SCCT, the EXE patch and
the remaster (GitHub releases), and the localization, optional audio, the
remastered UMD and optional Bink videos, 4K or 1080p (the download server).

:copyright: (c) 2026 by Dominik Wojtasik.
:license: MIT, see LICENSE for more details.
"""

# Download server (Cloudflare Worker + R2): files.json at its root lists every file
# the installer offers from it (path, size, unpacked size, version); each file is
# served at its "path" under the same address.
DOWNLOAD_BASE_URL = "https://downloads.scct-remaster.workers.dev/"
FILES_JSON_NAME = "files.json"

# File names of the components.
PATCH_EXE_NAME = "patch_exe.exe"
REMASTER_EXE_NAME = "remaster_patch_exe.exe"
LOCALIZATION_NAME = "Localization.zip"
UMD_NAME = "UMD_Remastered.zip"

ENHANCED_REPO = "Joshhhuaaa/EnhancedSCCT"
REMASTER_REPO = "dwojtasik/SCCT-Repack"

# Written into the game directory (next to System\).
STATE_FILE_NAME = "SCCT_Remaster_Install.json"
LOG_FILE_NAME = "SCCT_Remaster_Install.log"
WORK_DIR_NAME = "_RemasterInstaller"


def repo_url(repo: str) -> str:
    """Browser link of a GitHub repository (``owner/name``)."""
    return f"https://github.com/{repo}"


def download_url_for(path: str) -> str:
    """URL of a file on the download server (``path`` as in files.json, ``/`` separated)."""
    from urllib.parse import quote

    return DOWNLOAD_BASE_URL + quote(path.lstrip("/"), safe="/")
