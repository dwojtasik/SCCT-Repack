#!/usr/bin/env python3

"""
scct.installer.components
~~~~~~~~~~~~~~~~~~~~~~~~~
What can be installed (a predefined list, filled in from files.json on the
download server and the latest GitHub releases), its state on this PC, and the runner
that downloads and installs the selected parts in order.

Install order: Enhanced SCCT -> patch_exe -> remaster_patch_exe ->
UMD Remastered -> Bink videos (4K or 1080p) -> Localization, audio.

:copyright: (c) 2026 by Dominik Wojtasik.
:license: MIT, see LICENSE for more details.
"""

from __future__ import annotations

import json
import re
import shutil
import subprocess
import sys
import threading
import urllib.error
from concurrent.futures import ThreadPoolExecutor
from dataclasses import dataclass, field
from pathlib import Path
from typing import Callable

from scct.installer import (
    ENHANCED_REPO,
    FILES_JSON_NAME,
    LOCALIZATION_NAME,
    PATCH_EXE_NAME,
    REMASTER_EXE_NAME,
    REMASTER_REPO,
    UMD_NAME,
    WORK_DIR_NAME,
    download_url_for,
)
from scct.installer import archive, defender, github
from scct.installer.locate import exe_of
from scct.patch import is_patched
from scct.installer.net import Cancelled, DownloadError, download_url, open_url, total_size
from scct.installer.state import InstallState, detect_existing, file_version, remaster_dll_version

CREATE_NO_WINDOW = 0x08000000
EXE_TIMEOUT = 15 * 60

GROUP_BASE = "base"
GROUP_AUDIO = "audio"
GROUP_UMD = "umd"
GROUP_VIDEO = "video"

GROUP_TITLES = {
    GROUP_BASE: "Base (Enhanced SCCT, Remastered patch, translations)",
    GROUP_UMD: "Remastered game data (meshes, 4K textures)",
    GROUP_VIDEO: "Bink videos",
    GROUP_AUDIO: "Additional audio",
}
GROUP_ORDER = [GROUP_BASE, GROUP_UMD, GROUP_VIDEO, GROUP_AUDIO]
# Every status text the installer shows (longest variants), for sizing the status column.
STATUS_SAMPLES = (
    "checking...",
    "not installed",
    "older version",
    "older version (DLL 88.88.88)",
    "installed, up to date",
    "installed, up to date (DLL 88.88.88)",
    "update available",
    "update available (installed v8.8.8)",
    "update available (DLL 88.88.88)",
    "already patched",
    "not patched",
    "not patched (EXE was replaced)",
    "needs the large UMD patch ticked",
    "needs the Remaster patch ticked",
)
UP_TO_DATE = "installed, up to date"
# Video files ticked by default (file name contains one of these words).
VIDEO_DEFAULT_RE = re.compile(r"story|background|bg", re.I)
# Display names of known video packs (file name part before "Videos", lower case).
VIDEO_NAMES = {"menubg": "Backgrounds", "menubackground": "Backgrounds", "menubackgrounds": "Backgrounds"}
# The video packs come in two qualities (the pack's file name: _4K30FPS, _1080P60FPS, ...); the
# installer shows one quality of each pack at a time (picked per pack). Both replace the same files in
# Data\Videos.
VIDEO_QUALITIES = ("4K", "1080p")
VIDEO_QUALITY_RE = re.compile(r"_(4K|1080P)", re.I)
# A pack can also come in a newer version (``MenuBgVideos_4K30FPS_Updated.zip``), picked with the
# pack's "New" checkbox in place of the first one (same files in Data\Videos).
VIDEO_NEW_RE = re.compile(r"_Updated\b", re.I)
# Installed first, in this order; then UMD Remastered and the videos, then the rest (see ordered()).
KEY_ORDER = ["enhanced", "patch_exe", "remaster"]
# Files of the video packs (in Data\Videos; by pack, both qualities) with the size of the game's
# own video of the same name. Each pack replaces only some of the game's videos (Backgrounds: 2 files).
VIDEO_FILES = {
    "menubg": {
        "back_menu_PC.bik": 4776172,
        "back_menu_PC_Coop.bik": 4788696,
    },
    "menu": {
        "Credits.bik": 57246540,
        "ESRB.bik": 256092,
        "introteaser_PC.bik": 55614764,
        "logos_PC.bik": 4449176,
    },
    "story": {
        "01_lighthouse_intro.bik": 97841036,
        "02_cargoship_intro.bik": 21927836,
        "03_bank_intro.bik": 24172392,
        "04_penthouse_intro.bik": 23900404,
        "05_displace01_intro.bik": 29064664,
        "06_hokkaido_intro.bik": 78723192,
        "07_battery_intro.bik": 27629148,
        "08_seoulone_intro.bik": 20924872,
        "09_seoultwo_intro.bik": 40099488,
        "09_Seoultwo_outro.bik": 11461288,
        "10_bathhouse_intro.bik": 27554404,
        "10_BathHouse_outro.bik": 6015948,
        "11_kokubososho_intro.bik": 25964748,
        "11_kokubososho_outro.bik": 35417172,
    },
    "training": {
        "training_01_Gadgets-1.bik": 41787308,
        "training_02_Gadgets-2.bik": 48050200,
        "training_03_Stealth Basic.bik": 38329980,
        "training_04_Cool moves.bik": 32629600,
        "training_05_Athletic moves.bik": 30475844,
        "training_06_Closer than ever.bik": 21664656,
        "training_07_Hacking.bik": 18400940,
        "training_08_Doors.bik": 41235644,
        "training_09_Fire and movement.bik": 12930252,
        "training_10_Whatnottodo.bik": 31754320,
    },
}
# A video pack counts as installed when its files on disk are at least this many times
# bigger than the game's own videos (each pack is 5x to 22x bigger in total).
VIDEO_UPSCALED_FACTOR = 2

LogFn = Callable[[str], None]


@dataclass
class RemoteFile:
    """A file on the download server (listed in files.json)."""

    path: str  # "path" in files.json, e.g. "Audio/deu.zip"
    url: str

    @property
    def name(self) -> str:
        return self.path.rsplit("/", 1)[-1]


@dataclass
class Component:
    """One checkbox in the installer."""

    key: str
    group: str
    label: str
    kind: str  # "github" | "exe" | "archive" | "file"
    entry: RemoteFile | None = None
    asset: github.ReleaseAsset | None = None
    size: int | None = None
    remote_version: str = ""  # "version" from files.json (upload date)
    unpacked_size: int | None = None  # bytes on disk after installing (files.json)
    json_path: str = ""  # "path" in files.json (download server files)
    repo: str = ""  # GitHub repository (GitHub files)
    asset_name: str = ""  # GitHub file name; "" = the release's main archive
    base_label: str = ""  # label before the file name is known
    pending: bool = False  # still waiting for files.json / GitHub
    probed: bool = False
    status: str = ""
    default: bool = False
    note: str = ""
    available: bool = True
    up_to_date: bool = False
    hidden: bool = False  # installed through another component's checkbox (``linked``)
    quality: str = ""  # a video pack's: "4K" / "1080p" (video_quality)
    new: bool = False  # a video pack's newer version (video_new)
    linked: list["Component"] = field(default_factory=list)

    def parts(self) -> list["Component"]:
        """This component and the ones tied to its checkbox."""
        return [self] + [c for c in self.linked if c.available]

    def to_install(self) -> list["Component"]:
        """Parts to install when the checkbox is ticked: the ones not up to date, else all."""
        parts = [c for c in self.parts() if c.available]
        need = [c for c in parts if not c.up_to_date]
        return need or parts

    @property
    def total_size(self) -> int | None:
        sizes = [c.size for c in self.parts()]
        return None if any(s is None for s in sizes) else sum(sizes)

    @property
    def disk_size(self) -> int | None:
        """Bytes on disk after installing (``unpacked_size`` from files.json); None = unknown."""
        sizes = [c.unpacked_size for c in self.parts()]
        return None if any(s is None for s in sizes) else sum(sizes)

    @property
    def all_probed(self) -> bool:
        return all(c.probed for c in self.parts())

    @property
    def file_name(self) -> str:
        if self.asset is not None:
            return self.asset.name
        if self.entry is not None:
            return self.entry.name
        return self.key

    @property
    def version(self) -> str:
        if self.asset is not None:
            return self.asset.tag
        return self.remote_version

    def source_info(self) -> dict:
        """Fields stored in the install record."""
        if self.asset is not None:
            return {
                "source": "github",
                "repo": self.asset.repo or ENHANCED_REPO,
                "version": self.asset.tag,
                "file": self.asset.name,
                "size": self.size,
            }
        assert self.entry is not None
        return {
            "source": "download",
            "file": self.entry.path,
            "size": self.size,
            "version": self.version,
        }

    def matches_record(self, rec: dict) -> bool:
        """True when the record describes the same file revision as this component."""
        if self.asset is not None:
            return rec.get("source") == "github" and rec.get("version") == self.asset.tag
        if self.entry is None or rec.get("source") != "download" or rec.get("file") != self.entry.path:
            return False
        if self.size is not None and rec.get("size") not in (None, self.size):
            return False
        old, new = rec.get("version") or "", self.version
        return not old or not new or old == new


@dataclass
class Catalog:
    """Everything that can be installed, plus listing errors."""

    components: list[Component] = field(default_factory=list)
    errors: list[str] = field(default_factory=list)
    exe_patched: bool = False  # splintercell3.exe already reads large UMDs (checked in the EXE)
    remaster_installed: bool = False  # the remaster DLL is in the game (or recorded as installed)
    loaded: bool = False  # files.json and GitHub releases were read

    def by_group(self, group: str) -> list[Component]:
        return [c for c in self.components if c.group == group]

    def installed_video_quality(self, state: InstallState) -> str:
        """The quality of the recorded video packs ("" none; the 4K one when both)."""
        recorded = {c.quality for c in self.by_group(GROUP_VIDEO) if state.get(c.key)}
        return next((q for q in VIDEO_QUALITIES if q in recorded), "")

    def video_qualities(self) -> dict[str, list[str]]:
        """Each video pack's qualities (in VIDEO_QUALITIES order)."""
        out: dict[str, list[str]] = {}
        for c in self.by_group(GROUP_VIDEO):
            if not c.hidden:
                out.setdefault(video_pack(c.key), []).append(c.quality)
        return {pack: [q for q in VIDEO_QUALITIES if q in qs] for pack, qs in out.items()}

    def video_new_packs(self) -> set[str]:
        """Video packs that also come in a newer version."""
        return {video_pack(c.key) for c in self.by_group(GROUP_VIDEO) if c.new and not c.hidden}

    def installed_pack_new(self, state: InstallState, pack: str) -> bool | None:
        """Whether the recorded version of a video pack is the newer one (None: none recorded)."""
        recorded = [c.new for c in self.by_group(GROUP_VIDEO) if video_pack(c.key) == pack and state.get(c.key)]
        return any(recorded) if recorded else None

    def installed_pack_quality(self, state: InstallState, pack: str) -> str:
        """The recorded quality of one video pack ("" none; the 4K one when both)."""
        recorded = {c.quality for c in self.by_group(GROUP_VIDEO) if video_pack(c.key) == pack and state.get(c.key)}
        return next((q for q in VIDEO_QUALITIES if q in recorded), "")


LANGUAGE_NAMES = {
    "int": "English",
    "eng": "English",
    "deu": "Deutsch",
    "fra": "Français",
    "esp": "Español",
    "ita": "Italiano",
    "pol": "Polski",
    "rus": "Русский",
    "cze": "Čeština",
    "hun": "Magyar",
    "prt": "Português",
    "svk": "Slovenčina",
}


def describe_audio(path: str) -> str:
    """``Deutsch (deu.zip)``; unknown names stay as they are."""
    stem = re.split(r"[._\-\s]", path.rsplit("/", 1)[-1], maxsplit=1)[0].lower()
    lang = LANGUAGE_NAMES.get(stem)
    return f"{lang} ({path})" if lang else path


def video_quality(path: str) -> str:
    """``4K`` / ``1080p`` from a video pack's file name (``..._1080P60FPS.zip``); 4K when not named."""
    m = VIDEO_QUALITY_RE.search(path.rsplit("/", 1)[-1])
    return "1080p" if m and m.group(1).upper() == "1080P" else "4K"


def video_new(path: str) -> bool:
    """A video pack's newer version: ``MenuBgVideos_4K30FPS_Updated.zip``."""
    return bool(VIDEO_NEW_RE.search(path.rsplit("/", 1)[-1]))


def video_pack(path: str) -> str:
    """A video pack's name, the same for both qualities: ``TrainingVideos_4K30FPS.zip`` (also as a
    path or a ``video:`` key) -> ``training``."""
    head = re.split(r"[_\-\s.]", re.split(r"[/:]", path)[-1], maxsplit=1)[0]
    return (re.sub(r"(?i)videos?$", "", head) or head).lower()


def describe_video(path: str) -> str:
    """``Training (TrainingVideos_4K30FPS.zip)``: name before ``Videos`` / ``_``, words split."""
    stem = path.rsplit("/", 1)[-1].split(".", 1)[0]
    head = re.split(r"[_\-\s]", stem, maxsplit=1)[0]
    head = re.sub(r"(?i)videos?$", "", head) or head
    if head.lower() in VIDEO_NAMES:
        return f"{VIDEO_NAMES[head.lower()]} ({path})"
    words = re.sub(r"(?<=[a-z0-9])(?=[A-Z])", " ", head).strip()
    return f"{words[:1].upper()}{words[1:]} ({path})" if words else path


def _kind_for(name: str) -> str:
    return "archive" if name.lower().endswith((".zip", ".7z")) else "file"


# Predefined list shown at start (file names as in files.json). Sizes and versions
# come from files.json; GitHub files from the latest releases.
#   (key, group, label, json path | None, GitHub repo | None, GitHub file name | "" for main archive)
PREDEFINED = (
    ("enhanced", GROUP_BASE, "Enhanced SCCT", None, ENHANCED_REPO, ""),
    ("remaster", GROUP_BASE, "Remaster patch", None, REMASTER_REPO, REMASTER_EXE_NAME),
    ("localization", GROUP_BASE, "Localization", LOCALIZATION_NAME, None, ""),
    ("patch_exe", GROUP_UMD, "Large UMD support patch", None, REMASTER_REPO, PATCH_EXE_NAME),
    ("umd", GROUP_UMD, "UMD Remastered", UMD_NAME, None, ""),
    ("video:MenuBgVideos_4K30FPS.zip", GROUP_VIDEO, "", "4K BINK Videos/MenuBgVideos_4K30FPS.zip", None, ""),
    ("video:MenuVideos_4K30FPS.zip", GROUP_VIDEO, "", "4K BINK Videos/MenuVideos_4K30FPS.zip", None, ""),
    ("video:StoryVideos_4K60FPS.zip", GROUP_VIDEO, "", "4K BINK Videos/StoryVideos_4K60FPS.zip", None, ""),
    ("video:TrainingVideos_4K30FPS.zip", GROUP_VIDEO, "", "4K BINK Videos/TrainingVideos_4K30FPS.zip", None, ""),
    ("video:MenuBgVideos_1080P30FPS.zip", GROUP_VIDEO, "", "1080p BINK Videos/MenuBgVideos_1080P30FPS.zip", None, ""),
    ("video:MenuVideos_1080P30FPS.zip", GROUP_VIDEO, "", "1080p BINK Videos/MenuVideos_1080P30FPS.zip", None, ""),
    ("video:StoryVideos_1080P60FPS.zip", GROUP_VIDEO, "", "1080p BINK Videos/StoryVideos_1080P60FPS.zip", None, ""),
    ("video:TrainingVideos_1080P30FPS.zip", GROUP_VIDEO, "", "1080p BINK Videos/TrainingVideos_1080P30FPS.zip", None, ""),
    ("video:MenuBgVideos_4K30FPS_Updated.zip", GROUP_VIDEO, "", "4K BINK Videos/MenuBgVideos_4K30FPS_Updated.zip", None, ""),
    ("video:MenuBgVideos_1080P30FPS_Updated.zip", GROUP_VIDEO, "", "1080p BINK Videos/MenuBgVideos_1080P30FPS_Updated.zip", None, ""),
    ("audio:deu.zip", GROUP_AUDIO, "", "Audio/deu.zip", None, ""),
    ("audio:int.zip", GROUP_AUDIO, "", "Audio/int.zip", None, ""),
    ("audio:esp.zip", GROUP_AUDIO, "", "Audio/esp.zip", None, ""),
    ("audio:fra.zip", GROUP_AUDIO, "", "Audio/fra.zip", None, ""),
    ("audio:ita.zip", GROUP_AUDIO, "", "Audio/ita.zip", None, ""),
    ("audio:pol.zip", GROUP_AUDIO, "", "Audio/pol.zip", None, ""),
    ("audio:rus.zip", GROUP_AUDIO, "", "Audio/rus.zip", None, ""),
)
GROUP_PREFIX = {GROUP_AUDIO: "audio", GROUP_VIDEO: "video"}
# Rows that show their release version: "Remaster patch v1.9.0 (remaster_patch_exe.exe)".
VERSION_IN_LABEL = ("enhanced", "remaster")


def version_text(tag: str) -> str:
    """Release tag as shown in a row: "1.9.0" -> "v1.9.0", "v1.0" stays."""
    tag = tag.strip()
    return f"v{tag}" if tag[:1].isdigit() else tag


def _json_label(group: str, path: str, base: str = "") -> str:
    """Row text of a files.json entry: "Localization (Localization.zip)", "Deutsch (deu.zip)"."""
    name = path.rsplit("/", 1)[-1]
    if group == GROUP_AUDIO:
        return describe_audio(name)
    if group == GROUP_VIDEO:
        return describe_video(name)
    return f"{base} ({name})" if base else name


def _json_key(group: str, path: str) -> str:
    name = path.rsplit("/", 1)[-1]
    prefix = GROUP_PREFIX.get(group)
    return f"{prefix}:{name}" if prefix else f"file:{name}"


def initial_catalog() -> Catalog:
    """The predefined list, before anything is downloaded (all rows pending)."""
    cat = Catalog()
    for key, group, label, path, repo, asset_name in PREDEFINED:
        if path is not None:
            kind = _kind_for(path)
            text = _json_label(group, path, label)
        else:
            kind = "github" if not asset_name else "exe"
            text = label
        cat.components.append(
            Component(
                key, group, text, kind, json_path=path or "", repo=repo or "", asset_name=asset_name,
                base_label=label or text, pending=True, quality=video_quality(path) if group == GROUP_VIDEO else "",
                new=group == GROUP_VIDEO and video_new(path),
            )
        )
    return cat


def _fetch_files_json() -> dict:
    """Download and parse files.json from the download server."""
    resp = open_url(download_url_for(FILES_JSON_NAME))
    try:
        data = json.loads(resp.read().decode("utf-8-sig"))
    finally:
        resp.close()
    if not isinstance(data, dict) or not isinstance(data.get("files"), list):
        raise ValueError(f"{FILES_JSON_NAME}: unexpected content")
    return data


def load_remote(cat: Catalog, log: LogFn) -> bool:
    """Fill the catalog from files.json (download server) and the GitHub releases.

    Entries of files.json that are not in the predefined list are added at the
    end of their group. Returns True when rows were added (the list must be rebuilt).
    """
    added = False
    gh_sizes: dict = {}
    by_path = {c.json_path.lower(): c for c in cat.components if c.json_path}

    # download server files
    try:
        data = _fetch_files_json()
        if isinstance(data.get("github"), dict):
            gh_sizes = data["github"]
        listed: set[str] = set()
        for f in data["files"]:
            try:
                path = str(f["path"])
                group = str(f.get("group") or GROUP_BASE)
                entry = RemoteFile(path=path, url=download_url_for(path))
            except (KeyError, TypeError):
                continue
            listed.add(path.lower())
            comp = by_path.get(path.lower())
            if comp is None:
                if group not in GROUP_TITLES:
                    continue
                comp = Component(
                    _json_key(group, path), group, _json_label(group, path), _kind_for(path), json_path=path,
                    quality=video_quality(path) if group == GROUP_VIDEO else "",
                    new=group == GROUP_VIDEO and video_new(path),
                )
                last = max((i for i, c in enumerate(cat.components) if c.group == group), default=len(cat.components) - 1)
                cat.components.insert(last + 1, comp)
                by_path[path.lower()] = comp
                added = True
            comp.entry = entry
            comp.size = f.get("size") if isinstance(f.get("size"), int) else None
            comp.unpacked_size = f.get("unpacked_size") if isinstance(f.get("unpacked_size"), int) else None
            comp.remote_version = str(f.get("version") or "")
            comp.probed = comp.size is not None
            comp.pending = False
        for c in cat.components:
            if c.json_path and c.json_path.lower() not in listed:
                c.pending, c.available, c.note = False, False, f"not in {FILES_JSON_NAME}"
        log(f"{FILES_JSON_NAME}: {len(listed)} files")
    except (OSError, RuntimeError, ValueError) as exc:
        cat.errors.append(f"cannot read {FILES_JSON_NAME} from the download server: {exc}")
        for c in cat.components:
            if c.json_path and c.pending:
                c.pending, c.available, c.note = False, False, "file list not reachable"

    # Disk sizes of the GitHub files: "github": {"<key>": {"unpacked_size": N}} in files.json.
    # The large UMD patch only changes splintercell3.exe, so it adds nothing.
    for c in cat.components:
        if c.key == "patch_exe":
            c.unpacked_size = 0
        elif c.repo and isinstance(gh_sizes.get(c.key), dict):
            n = gh_sizes[c.key].get("unpacked_size")
            c.unpacked_size = n if isinstance(n, int) else None

    # GitHub releases
    for repo in dict.fromkeys(c.repo for c in cat.components if c.repo):
        try:
            assets = github.latest_assets(repo)
        except (OSError, RuntimeError, ValueError) as exc:
            cat.errors.append(f"{repo} release lookup failed: {exc}")
            assets = []
        main = github.latest_release_from(assets, repo) if assets else None
        for c in cat.components:
            if c.repo != repo:
                continue
            asset = github.find_asset(assets, c.asset_name) if c.asset_name else main
            c.pending = False
            if asset is None:
                c.available = False
                c.note = (f"{c.asset_name or 'archive'} not in the latest release") if assets else "GitHub not reachable"
                continue
            c.asset = asset
            c.size = asset.size
            c.probed = asset.size is not None
            name = c.base_label
            if c.key in VERSION_IN_LABEL and asset.tag:
                name += f" {version_text(asset.tag)}"
            c.label = f"{name} ({asset.name})"
        log(f"{repo}: release {assets[0].tag if assets else '?'}")
    cat.loaded = True
    return added


def asset_size(url: str) -> int | None:
    """Size of a download from its headers (one-byte range request)."""
    try:
        with open_url(url, {"Range": "bytes=0-0"}, timeout=30) as resp:
            return total_size(resp, 0)
    except OSError:
        return None


def probe_sizes(cat: Catalog, on_update: Callable[[Component], None], workers: int = 4) -> None:
    """Sizes of GitHub files the release list did not give (rate-limited API fallback)."""

    def _one(comp: Component) -> None:
        if comp.asset is not None and not comp.probed:
            comp.size = asset_size(comp.asset.url)
            comp.probed = True
        on_update(comp)

    with ThreadPoolExecutor(max_workers=workers) as pool:
        list(pool.map(_one, [c for c in cat.components if c.available]))


def detect_media(cat: Catalog, game_dir: Path) -> set[str]:
    """Keys of video / audio packs already on disk without a record.

    Video: the pack's .bik files in Data/Videos are at least ``VIDEO_UPSCALED_FACTOR`` times bigger
    than the game's own videos of the same names (any quality or version: all packs of that name count).
    Audio: Data/Sounds/<code>
    (deu, int, ...) is a folder with files in it.
    """
    found: set[str] = set()
    data = Path(game_dir) / "Data"
    for c in cat.components:
        name = (c.json_path.rsplit("/", 1)[-1] if c.json_path else c.file_name).lower()
        try:
            if c.group == GROUP_VIDEO:
                files = VIDEO_FILES.get(video_pack(name), {})
                present = [(data / "Videos" / f, orig) for f, orig in files.items() if (data / "Videos" / f).is_file()]
                on_disk = sum(p.stat().st_size for p, _ in present)
                if present and on_disk >= sum(orig for _, orig in present) * VIDEO_UPSCALED_FACTOR:
                    found.add(c.key)
            elif c.group == GROUP_AUDIO and name.endswith(".zip"):
                folder = data / "Sounds" / name[:-4]
                if folder.is_dir() and any(p.is_file() for p in folder.iterdir()):
                    found.add(c.key)
        except OSError:
            continue
    return found


def apply_state(cat: Catalog, state: InstallState) -> None:
    """Set status text and default checkbox of every component from the install record.

    Only the record decides what is up to date: files on disk without a record
    (installed by hand or by an older setup) show as "older version" and are
    ticked to be downloaded again. The remaster DLL shows its version.
    """
    found = detect_existing(state.game_dir) | detect_media(cat, state.game_dir)
    dll = remaster_dll_version(state.game_dir)
    cat.remaster_installed = bool(dll or state.get("remaster"))
    # The EXE itself tells whether the large UMD patch is in place (a few ms to read).
    cat.exe_patched = is_patched(exe_of(state.game_dir))
    recorded_packs = {video_pack(c.key) for c in cat.by_group(GROUP_VIDEO) if state.get(c.key)}
    for c in cat.components:
        rec = state.get(c.key)
        if c.pending:
            c.up_to_date = False
            c.status = "checking..."
            c.default = c.group in (GROUP_BASE, GROUP_UMD) or (
                c.group == GROUP_VIDEO and bool(VIDEO_DEFAULT_RE.search(c.json_path))
            )
            continue
        c.up_to_date = bool(c.available and rec and c.matches_record(rec))
        if c.key == "patch_exe" and c.available:
            if not cat.exe_patched:
                c.up_to_date = False
                c.status = "not patched" + (" (EXE was replaced)" if rec else "")
                c.default = True
                continue
            if not rec:
                # Patched by hand / an older setup: up to date for UMD Remastered,
                # but ticked so the installer's own patch is applied and recorded once.
                c.up_to_date = True
                c.status, c.default = "already patched", True
                continue
        if not c.available:
            c.status, c.default = c.note or "unavailable", False
        elif rec and c.matches_record(rec):
            c.status, c.default = UP_TO_DATE, False
        elif rec:
            old = rec.get("version") or ""
            c.status = f"update available (installed {old[:16]})" if c.asset is not None and old else "update available"
            c.default = True
        else:
            c.status = "older version" if c.key in found else "not installed"
            c.default = c.group in (GROUP_BASE, GROUP_UMD) or (
                c.group == GROUP_VIDEO and bool(VIDEO_DEFAULT_RE.search(c.entry.name if c.entry else c.label))
                and video_pack(c.key) not in recorded_packs   # that pack is in, in another quality / version
            )
        if c.key == "remaster" and c.available and dll:
            c.status += f" (DLL {dll})"
    # Checkboxes with tied parts (UMD + EXE patch): show what still needs installing.
    for c in cat.components:
        if not c.linked or not c.available:
            continue
        others = [p for p in c.linked if p.available and not p.up_to_date]
        if c.up_to_date and others:
            c.status = "; ".join(f"{p.file_name}: {p.status}" for p in others)
            c.default = any(p.default for p in others)


def ordered(comps: list[Component]) -> list[Component]:
    """Install order: Enhanced SCCT, large UMD patch, remaster patch, UMD Remastered, videos
    (biggest download first), then everything else (biggest download first)."""

    def _rank(c: Component) -> tuple[int, int, str]:
        if c.key in KEY_ORDER:
            return (KEY_ORDER.index(c.key), 0, c.key)
        if c.key == "umd":
            return (len(KEY_ORDER), 0, c.key)
        if c.group == GROUP_VIDEO:
            return (len(KEY_ORDER) + 1, -(c.size or 0), c.key)
        return (len(KEY_ORDER) + 2, -(c.size or 0), c.key)

    return sorted(comps, key=_rank)


def required_space(comps: list[Component], keep_downloads: bool) -> int:
    """Most disk space taken at any point of the install, in bytes.

    With kept downloads that is every download plus everything unpacked. Otherwise each
    file is downloaded, unpacked (or run) and deleted before the next one, so the peak is
    the largest "unpacked so far + this download + this file unpacked", in install order.
    Unknown sizes count as 0.
    """
    if keep_downloads:
        return sum((c.size or 0) + (c.unpacked_size or 0) for c in comps)
    done = peak = 0
    for c in ordered(comps):
        peak = max(peak, done + (c.size or 0) + (c.unpacked_size or 0))
        done += c.unpacked_size or 0
    return peak


def game_running(game_dir: Path) -> bool:
    """True when splintercell3.exe is in use (the game is running)."""
    try:
        with open(exe_of(game_dir), "r+b"):
            return False
    except PermissionError:
        return True
    except OSError:
        return False


def can_write(game_dir: Path) -> bool:
    """True when files can be created in ``System``."""
    probe = Path(game_dir) / "System" / ".remaster_write_test"
    try:
        probe.write_bytes(b"")
        probe.unlink()
        return True
    except OSError:
        return False


# ThirteenAG's Widescreen Fix (System\): its ASI loaders (msvfw32.dll, msacm32.dll), its plugin and its
# controller layer (Xidi: Xidi.32.dll, Xidi.ini and its own dinput8.dll). Enhanced SCCT includes the fix;
# with these files the game's file calls pass by Enhanced SCCT's loader (its texts, its files in
# System\Enhanced) and the remaster (the REMASTER tab). Removed on request before installing.
WSF_FILES = (
    "msvfw32.dll",
    "msacm32.dll",
    "scripts/SplinterCellChaosTheory.WidescreenFix.asi",
    "scripts/SplinterCellChaosTheory.WidescreenFix.ini",
    "Xidi.32.dll",
    "Xidi.ini",
)


def widescreen_fix_files(game_dir: Path) -> list[Path]:
    """The Widescreen Fix's files in the game's System folder (dinput8.dll only when it is Xidi's, not
    Enhanced SCCT's ASI loader)."""
    system = exe_of(game_dir).parent
    found = [system / name for name in WSF_FILES if (system / name).is_file()]
    dinput = system / "dinput8.dll"
    try:
        if dinput.is_file() and dinput.stat().st_size < 1 << 20 and b"Xidi" in dinput.read_bytes():
            found.append(dinput)
    except OSError:
        pass
    return found


@dataclass
class RunOptions:
    keep_downloads: bool = False
    source_dirs: list[Path] = field(default_factory=list)
    remove_files: list[Path] = field(default_factory=list)   # deleted before installing


class Runner:
    """Downloads and installs components on a worker thread."""

    def __init__(
        self,
        game_dir: Path,
        state: InstallState,
        log: LogFn,
        progress: Callable[[str, int, int | None], None],
        step: Callable[[int, int, str], None],
        options: RunOptions | None = None,
        ask: Callable[[str, str], bool] | None = None,
    ) -> None:
        self.game_dir = Path(game_dir)
        self.state = state
        self.log = log
        self.progress = progress
        self.step = step
        self.ask = ask or (lambda title, text: False)   # yes / no question to the user (GUI thread)
        self.options = options or RunOptions()
        self.cancel = threading.Event()
        self.work = self.game_dir / WORK_DIR_NAME
        self.downloads = self.work / "downloads"

    # ------------------------------------------------------------ helpers

    def _local_copy(self, comp: Component) -> Path | None:
        """A matching file from ``--source-dir`` (same name, same size when known)."""
        for d in self.options.source_dirs:
            for cand in (d / comp.file_name, d / Path(comp.entry.path if comp.entry else comp.file_name)):
                if cand.is_file() and (comp.size is None or cand.stat().st_size == comp.size):
                    return cand
        return None

    def _fetch(self, comp: Component) -> tuple[Path, bool]:
        """Download (or reuse) the component file. Returns (path, is_temporary)."""
        local = self._local_copy(comp)
        if local is not None:
            self.log(f"using local file {local}")
            return local, False
        dest = self.downloads / comp.file_name
        label = f"Downloading {comp.file_name}"
        self.log(f"{label} ...")

        def _prog(done: int, total: int | None) -> None:
            self.progress(label, done, total)

        url = comp.asset.url if comp.asset is not None else comp.entry.url if comp.entry is not None else ""
        try:
            download_url(url, dest, _prog, self.cancel, comp.size)
        except urllib.error.HTTPError as exc:
            where = "GitHub" if comp.asset is not None else "the download server"
            raise DownloadError(
                f"{comp.file_name}: {where} answered HTTP {exc.code} ({exc.reason}). Try again later, or download it "
                f"in a browser from {url} and pick its folder with --source-dir"
            ) from exc
        if comp.size is None:
            comp.size = dest.stat().st_size
        return dest, True

    def _was_blocked(self, exc: BaseException, path: Path | None) -> bool:
        """The failure came from the antivirus: a "contains a virus" error, or the file
        is now refused or gone (quarantined)."""
        if defender.is_virus_error(exc):
            return True
        if path is None:   # the download itself failed: its file was removed under it
            name = getattr(exc, "filename", None)
            return isinstance(exc, FileNotFoundError) and bool(name) and Path(name).parent == self.downloads
        return path.is_relative_to(self.work) and (not path.exists() or defender.is_blocked(path))

    def _allow(self, comp: Component) -> defender.Exclusion:
        """Windows Security blocked the file (a false positive): ask the user to add a
        temporary exception for the work folder. Returns it (to remove after the file)."""
        name = comp.file_name
        self.log(f"Windows Security blocked {name} (reported as a threat)")
        question = (
            f"Windows Security blocked {name} as a threat, so it cannot be installed.\n\n"
            f"This is a false positive: the file is the official one from {'GitHub' if comp.asset else 'the download server'}.\n\n"
            f"The installer can add a Windows Security exception for its work folder\n{self.work}\n"
            "while it downloads and installs this file again, and remove it right after. "
            "Windows will ask for administrator permission.\n\n"
            "Add the exception?"
        )
        if not self.ask("Windows Security", question):
            raise RuntimeError(
                f"{name} is blocked by Windows Security; allow it (or add an exception for {self.work}) "
                "and run the installer again"
            )
        excl = defender.Exclusion(self.work)
        try:
            excl.add()
        except RuntimeError as exc:
            raise RuntimeError(f"could not add a Windows Security exception: {exc}") from exc
        self.log(f"Windows Security exception added for {self.work} (removed after {name})")
        if not excl.confirmed:
            self.log("Windows Security did not list the exception yet; going on")
        return excl

    def _run_exe(self, exe: Path, comp: Component) -> None:
        game_exe = exe_of(self.game_dir)
        self.progress(f"Running {comp.file_name}", 0, None)
        self.log(f"running {comp.file_name} {game_exe}")
        flags = CREATE_NO_WINDOW if sys.platform == "win32" else 0
        proc = subprocess.run(
            [str(exe), str(game_exe)],
            cwd=str(game_exe.parent),
            stdin=subprocess.DEVNULL,
            stdout=subprocess.PIPE,
            stderr=subprocess.STDOUT,
            timeout=EXE_TIMEOUT,
            creationflags=flags,
        )
        for line in proc.stdout.decode("utf-8", errors="replace").splitlines():
            line = line.strip()
            if line and not line.startswith("Press Enter"):
                self.log(f"  {line}")
        if proc.returncode != 0:
            raise RuntimeError(f"{comp.file_name} failed (exit code {proc.returncode})")

    def _check_space(self, need: int, what: str) -> None:
        free = shutil.disk_usage(self.game_dir).free
        if free < need:
            raise RuntimeError(
                f"not enough free space for {what}: {need / (1 << 30):.1f} GB needed, {free / (1 << 30):.1f} GB free"
            )

    def _install(self, comp: Component) -> dict:
        info = comp.source_info()
        path: Path | None = None
        temporary = False
        excl: defender.Exclusion | None = None
        files: list[str] = []
        try:
            # Windows Security can refuse the file at any point (while it is written, read
            # back or unpacked): then, with the user's consent, once more inside an exception.
            for attempt in (1, 2):
                try:
                    path, temporary = self._fetch(comp)
                    files = self._apply(comp, path, info)
                    break
                except Cancelled:
                    raise
                except (OSError, RuntimeError, subprocess.SubprocessError) as exc:
                    if attempt == 2 or not self._was_blocked(exc, path):
                        raise
                    self.log(f"ERROR: {exc}")
                    excl = self._allow(comp)
                    if path is not None and path.is_relative_to(self.work):
                        try:
                            path.unlink(missing_ok=True)
                        except OSError:
                            pass
        finally:
            if path is not None and temporary and not self.options.keep_downloads:
                try:
                    path.unlink(missing_ok=True)
                except OSError:
                    pass
            if excl is not None:
                excl.remove()
                self.log("Windows Security exception removed")
        info["label"] = comp.label
        if files:
            info["files"] = files
        return info

    def _apply(self, comp: Component, path: Path, info: dict) -> list[str]:
        """Run or unpack the fetched file. Returns the written game files."""
        files: list[str] = []
        if comp.kind == "exe":
            self._run_exe(path, comp)
            if comp.key == "remaster":
                ver = file_version(self.game_dir / "System" / "AVIFIL32.dll")
                if ver:
                    info["dll_version"] = ver
                    self.log(f"remaster DLL {ver} installed")
        elif comp.kind in ("archive", "github"):
            label = f"Unpacking {comp.file_name}"
            self.log(f"{label} ...")

            def _prog(done: int, total: int) -> None:
                self.progress(label, done, total)

            loose = "Data/Videos" if comp.group == GROUP_VIDEO else ""
            if path.suffix.lower() == ".7z":
                files = archive.extract_7z(
                    path,
                    self.game_dir,
                    self.work / "stage",
                    _prog,
                    self.cancel,
                    keep_existing=lambda rel: rel.lower().endswith(".ini") and "/plugins/" in rel.lower(),
                    log=self.log,
                    loose_dir=loose,
                )
            else:
                self._check_space(archive.zip_unpacked_size(path), comp.file_name)
                files = archive.extract_zip(
                    path, self.game_dir, _prog, self.cancel, loose_dir=loose, staging=self.work / "stage"
                )
            self.log(f"{len(files)} files written")
        else:
            rel = ("Data/Videos/" if comp.group == GROUP_VIDEO else "") + comp.file_name
            target = self.game_dir / rel
            target.parent.mkdir(parents=True, exist_ok=True)
            if target.exists():
                archive.make_writable(target)
            shutil.copy2(path, target)
            files = [rel]
            self.log(f"copied to {rel}")
        return files

    def _other_quality(self, comp: Component) -> list[str]:
        """Recorded keys of the same video pack in the other quality or version."""
        pack = video_pack(comp.key)
        return [key for key in list(self.state.components)
                if key.startswith("video:") and key != comp.key and video_pack(key) == pack]

    def _remove(self, files: list[Path]) -> None:
        for f in files:
            rel = f.relative_to(self.game_dir)
            try:
                f.unlink()
                self.log(f"removed {rel}")
            except FileNotFoundError:
                pass
            except OSError as exc:
                self.log(f"ERROR: {rel} not removed: {exc}")

    # ------------------------------------------------------------ main

    def run(self, comps: list[Component]) -> tuple[list[str], list[str]]:
        """Install ``comps`` in order. Returns (installed labels, failed labels)."""
        todo = ordered(comps)
        installed: list[str] = []
        failed: list[str] = []
        self.downloads.mkdir(parents=True, exist_ok=True)
        if self.options.remove_files:
            self.log("== Widescreen Fix's files")
            self._remove(self.options.remove_files)
        try:
            for i, comp in enumerate(todo):
                if self.cancel.is_set():
                    raise Cancelled()
                self.step(i, len(todo), comp.label)
                self.log(f"== {comp.label}")
                try:
                    info = self._install(comp)
                except Cancelled:
                    raise
                except (OSError, RuntimeError, subprocess.SubprocessError) as exc:
                    self.log(f"ERROR: {exc}")
                    failed.append(comp.label)
                    if comp.key == "enhanced":
                        # everything else is installed on top of Enhanced SCCT
                        self.log("stopped: the other parts need Enhanced SCCT installed first")
                        failed += [c.label for c in todo[i + 1 :]]
                        break
                    continue
                self.state.record(comp.key, info)
                if comp.group == GROUP_VIDEO:   # its files replaced the other quality's pack of that name
                    for key in self._other_quality(comp):
                        self.state.forget(key)
                installed.append(comp.label)
                self.log("done")
            self.step(len(todo), len(todo), "")
        except Cancelled:
            self.log("cancelled - finished parts are kept; run the installer again to resume downloads")
            failed += [c.label for c in todo if c.label not in installed and c.label not in failed]
        finally:
            self.state.add_history(installed, failed)
            # Without "Keep downloaded files" the work folder goes, unless it holds an
            # unfinished download (after a cancel or an error) that a re-run resumes.
            if not self.options.keep_downloads and not any(self.work.rglob("*.part")):
                shutil.rmtree(self.work, ignore_errors=True)
        return installed, failed
