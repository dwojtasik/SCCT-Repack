#!/usr/bin/env python3

"""
remaster_installer
~~~~~~~~~~~~~~~~~~
One-file installer for Splinter Cell: Chaos Theory Remastered.

Finds the game (Steam, Ubisoft Connect, registry; otherwise asks for
splintercell3.exe), then downloads and installs, as selected:

    1. Enhanced SCCT (latest GitHub release)
    2. patch_exe.exe            (run on splintercell3.exe)
    3. remaster_patch_exe.exe   (run on splintercell3.exe)
    4. UMD_Remastered.zip
    5. Bink videos (4K or 1080p)
    6. Localization.zip         (with the remaster patch) + optional audio files

What was installed is recorded in SCCT_Remaster_Install.json in the game folder.

:copyright: (c) 2026 by Dominik Wojtasik.
:license: MIT, see LICENSE for more details.
"""

from __future__ import annotations

import argparse
import sys
from pathlib import Path

from scct import __version__


def _get_parser() -> argparse.ArgumentParser:
    parser = argparse.ArgumentParser(
        prog="remaster_installer",
        description="Download and install Splinter Cell: Chaos Theory Remastered (with Enhanced SCCT).",
    )
    parser.add_argument(
        "--game",
        type=Path,
        help="Game folder or path to System\\splintercell3.exe (default: found automatically).",
    )
    parser.add_argument(
        "--source-dir",
        type=Path,
        action="append",
        default=[],
        help="Folder with already downloaded files (same names as on the download server / GitHub); "
        "matching files are used instead of downloading. Can be given more than once.",
    )
    parser.add_argument("--keep-downloads", action="store_true", help="Keep downloaded files after installing.")
    parser.add_argument("-v", "--version", action="version", version=f"%(prog)s {__version__}")
    return parser


def _main(argv: list[str] | None = None) -> int:
    if sys.stdout is None or sys.stderr is None:  # windowed EXE: argparse output has nowhere to go
        import os

        devnull = open(os.devnull, "w", encoding="utf-8")
        sys.stdout = sys.stdout or devnull
        sys.stderr = sys.stderr or devnull
    args = _get_parser().parse_args(argv if argv is not None else sys.argv[1:])
    from scct.installer.gui import run_gui

    run_gui(args.game, [d for d in args.source_dir if d.is_dir()], args.keep_downloads)
    return 0


if __name__ == "__main__":
    raise SystemExit(_main())
