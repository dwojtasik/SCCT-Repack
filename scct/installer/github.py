#!/usr/bin/env python3

"""
scct.installer.github
~~~~~~~~~~~~~~~~~~~~~
Latest GitHub release lookup (Enhanced SCCT).

:copyright: (c) 2026 by Dominik Wojtasik.
:license: MIT, see LICENSE for more details.
"""

from __future__ import annotations

import re
import urllib.parse
from dataclasses import dataclass

from scct.installer.net import fetch_json, fetch_text, open_url

ARCHIVE_EXTS = (".7z", ".zip")


@dataclass
class ReleaseAsset:
    """Downloadable file of a GitHub release."""

    tag: str
    name: str
    url: str
    size: int | None
    published: str = ""
    page: str = ""  # release page in the browser
    repo: str = ""


def _pick(names: list[str], repo: str) -> str | None:
    """Prefer an archive whose name contains the repository name (``Enhanced-SCCT-v1.0.7z``)."""
    archives = [n for n in names if n.lower().endswith(ARCHIVE_EXTS)]
    if not archives:
        return None
    key = re.sub(r"[^a-z]", "", repo.split("/")[-1].lower())
    for n in archives:
        if key and key in re.sub(r"[^a-z]", "", n.lower()):
            return n
    return archives[0]


def latest_assets(repo: str) -> list[ReleaseAsset]:
    """All files attached to the latest release of ``owner/name``.

    Uses the REST API; when that is rate limited (60 requests / hour per IP) it
    falls back to the ``releases/latest`` redirect and the expanded assets page,
    where sizes are not known (None).

    Args:
        repo (str): ``owner/name``.

    Returns:
        list[ReleaseAsset]: Release files (source code archives not included).
    """
    try:
        data = fetch_json(
            f"https://api.github.com/repos/{repo}/releases/latest",
            {"Accept": "application/vnd.github+json"},
        )
        tag = data.get("tag_name", "")
        page = data.get("html_url") or f"https://github.com/{repo}/releases/tag/{tag}"
        assets = [
            ReleaseAsset(
                tag=tag,
                name=a["name"],
                url=a["browser_download_url"],
                size=a.get("size"),
                published=data.get("published_at", ""),
                page=page,
                repo=repo,
            )
            for a in data.get("assets", [])
        ]
        if assets:
            return assets
    except (OSError, ValueError, KeyError):
        pass
    with open_url(f"https://github.com/{repo}/releases/latest") as resp:
        final = resp.geturl()
    tag = final.rstrip("/").rsplit("/", 1)[-1]
    html = fetch_text(f"https://github.com/{repo}/releases/expanded_assets/{tag}")
    names = [
        urllib.parse.unquote(n)
        for n in re.findall(rf'href="/{re.escape(repo)}/releases/download/{re.escape(tag)}/([^"]+)"', html)
    ]
    return [
        ReleaseAsset(
            tag=tag,
            name=n,
            url=f"https://github.com/{repo}/releases/download/{tag}/{urllib.parse.quote(n)}",
            size=None,
            page=final,
            repo=repo,
        )
        for n in dict.fromkeys(names)
    ]


def find_asset(assets: list[ReleaseAsset], name: str) -> ReleaseAsset | None:
    """Asset with this file name (case-insensitive)."""
    for a in assets:
        if a.name.lower() == name.lower():
            return a
    return None


def latest_release_from(assets: list[ReleaseAsset], repo: str) -> ReleaseAsset | None:
    """Main archive (``.7z`` / ``.zip``) among a release's files, None when there is none."""
    name = _pick([a.name for a in assets], repo)
    return find_asset(assets, name) if name else None


def latest_release(repo: str) -> ReleaseAsset:
    """Main archive (``.7z`` / ``.zip``) of the latest release of ``owner/name``."""
    assets = latest_assets(repo)
    name = _pick([a.name for a in assets], repo)
    if not name:
        raise RuntimeError(f"no archive found in the latest release of {repo}")
    asset = find_asset(assets, name)
    assert asset is not None
    return asset
