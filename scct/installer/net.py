#!/usr/bin/env python3

"""
scct.installer.net
~~~~~~~~~~~~~~~~~~
HTTP helpers (stdlib only): one cookie-aware opener, JSON/text fetch and
resumable downloads with progress and cancel. Large files are fetched over
a few connections at once (large byte ranges), which is faster from servers
that limit the speed of a single connection.

:copyright: (c) 2026 by Dominik Wojtasik.
:license: MIT, see LICENSE for more details.
"""

from __future__ import annotations

import http.client
import http.cookiejar
import json
import os
import ssl
import threading
import time
import urllib.error
import urllib.request
from pathlib import Path
from typing import Any, Callable

from scct import __version__

USER_AGENT = (
    "Mozilla/5.0 (Windows NT 10.0; Win64; x64) AppleWebKit/537.36 (KHTML, like Gecko) "
    f"Chrome/124.0 Safari/537.36 SCCT-Remaster-Installer/{__version__}"
)
CHUNK = 1 << 20
TIMEOUT = 60

# Parallel downloads: files larger than one SEGMENT are fetched as SEGMENT-sized byte
# ranges over up to CONNECTIONS connections. Every request is one operation on the
# download server (R2 counts operations per month), so segments are large and a broken
# connection continues its segment where it stopped instead of fetching it again.
# Segments are taken in file order, so the file grows almost front to back.
SEGMENT = 256 << 20
CONNECTIONS = 4
SEGMENT_TRIES = 4

ProgressFn = Callable[[int, int | None], None]


class Cancelled(Exception):
    """Raised when the user cancels a running download or extraction."""


class DownloadError(RuntimeError):
    """Raised when a download cannot be completed."""


def _ssl_context() -> ssl.SSLContext:
    """Return the TLS context for all HTTPS requests.

    Certificates are verified by the operating system (``truststore``: on Windows
    through CryptoAPI, as browsers do). Python's own check copies the Windows
    certificate stores into OpenSSL, which can build a chain through an expired copy
    of a certificate that is also there in a valid form and then fails with
    "certificate has expired" where browsers connect fine. Without ``truststore``
    (a run from source without it installed) Python's own check is used.

    Returns:
        ssl.SSLContext: Context that verifies server certificates.
    """
    try:
        import truststore
    except ImportError:
        return ssl.create_default_context()
    return truststore.SSLContext(ssl.PROTOCOL_TLS_CLIENT)


_COOKIES = http.cookiejar.CookieJar()
_OPENER = urllib.request.build_opener(
    urllib.request.HTTPCookieProcessor(_COOKIES),
    urllib.request.HTTPSHandler(context=_ssl_context()),
)


def open_url(url: str, headers: dict[str, str] | None = None, timeout: float = TIMEOUT):
    """Open ``url`` (redirects and cookies handled) and return the response.

    Args:
        url (str): URL to open.
        headers (dict[str, str] | None): Extra request headers.
        timeout (float): Socket timeout in seconds.

    Returns:
        http.client.HTTPResponse: Open response (caller closes it).
    """
    req = urllib.request.Request(url, headers={"User-Agent": USER_AGENT, **(headers or {})})
    return _OPENER.open(req, timeout=timeout)


def fetch_text(url: str, headers: dict[str, str] | None = None) -> str:
    """GET ``url`` and return the body decoded as UTF-8."""
    with open_url(url, headers) as resp:
        return resp.read().decode("utf-8", errors="replace")


def fetch_json(url: str, headers: dict[str, str] | None = None) -> Any:
    """GET ``url`` and parse the body as JSON."""
    return json.loads(fetch_text(url, headers))


def total_size(resp, start: int) -> int | None:
    """Full file size from Content-Range (206) or Content-Length (200)."""
    cr = resp.headers.get("Content-Range") or ""
    if "/" in cr:
        tail = cr.rsplit("/", 1)[1].strip()
        if tail.isdigit():
            return int(tail)
    cl = resp.headers.get("Content-Length")
    if cl and cl.isdigit():
        return int(cl) + (start if getattr(resp, "status", 200) == 206 else 0)
    return None


def stream_to_file(
    opener: Callable[[int], Any],
    dest: Path,
    progress: ProgressFn | None = None,
    cancel: threading.Event | None = None,
    expected_size: int | None = None,
) -> Path:
    """Download into ``dest`` through ``dest.part``, resuming a previous partial file.

    Args:
        opener (Callable[[int], Any]): Returns an open response for a byte offset
            (sends ``Range: bytes=<offset>-`` when the offset is not 0).
        dest (Path): Final file path.
        progress (ProgressFn | None): Called with (bytes done, total or None).
        cancel (threading.Event | None): Set to stop the download (raises Cancelled).
        expected_size (int | None): Known size; a finished file of that size is reused.

    Returns:
        Path: ``dest``.
    """
    dest.parent.mkdir(parents=True, exist_ok=True)
    if expected_size and dest.is_file() and dest.stat().st_size == expected_size:
        if progress:
            progress(expected_size, expected_size)
        return dest
    part = dest.with_name(dest.name + ".part")
    start = part.stat().st_size if part.is_file() else 0
    if expected_size and start > expected_size:
        part.unlink()
        start = 0
    resp = opener(start)
    try:
        status = getattr(resp, "status", 200)
        if start and status != 206:
            # Server ignored the range: start over.
            start = 0
        total = total_size(resp, start) or expected_size
        mode = "ab" if start else "wb"
        done = start
        with open(part, mode) as fh:
            while True:
                if cancel is not None and cancel.is_set():
                    raise Cancelled()
                buf = resp.read(CHUNK)
                if not buf:
                    break
                fh.write(buf)
                done += len(buf)
                if progress:
                    progress(done, total)
    finally:
        resp.close()
    if total is not None and done != total:
        raise DownloadError(f"{dest.name}: download incomplete ({done} of {total} bytes); run the installer again to resume")
    if dest.exists():
        os.chmod(dest, 0o666)
        dest.unlink()
    part.rename(dest)
    return dest


class _NoRanges(Exception):
    """The server answered a byte-range request with the whole file."""


class _WrongSize(DownloadError):
    """The file on the server is not the expected size (not worth retrying)."""


def download_parallel(
    url: str,
    dest: Path,
    size: int,
    progress: ProgressFn | None = None,
    cancel: threading.Event | None = None,
) -> Path:
    """Download ``url`` (``size`` bytes) into ``dest`` over up to ``CONNECTIONS`` connections.

    The file is written into ``dest.part`` at the segments' offsets. Progress is
    kept in ``dest.part.segments``, one line per segment: ``<index>`` when it is
    finished, ``<index> <bytes>`` when that many bytes of it are written; a later
    run continues from there. A ``.part`` without that list (from a
    single-connection download) counts as written up to its length.

    Raises:
        _NoRanges: The server does not serve byte ranges (the partial files are removed).
        DownloadError: A segment failed after retries, or the size on the server differs.
        Cancelled: ``cancel`` was set.
    """
    dest.parent.mkdir(parents=True, exist_ok=True)
    if dest.is_file() and dest.stat().st_size == size:
        if progress:
            progress(size, size)
        return dest
    part = dest.with_name(dest.name + ".part")
    listing = dest.with_name(dest.name + ".part.segments")
    count = (size + SEGMENT - 1) // SEGMENT

    def _length(i: int) -> int:
        return min(SEGMENT, size - i * SEGMENT)

    have = {i: 0 for i in range(count)}  # bytes written at the start of each segment
    if part.is_file() and part.stat().st_size <= size:
        if listing.is_file():
            for line in listing.read_text(encoding="ascii", errors="ignore").splitlines():
                fields = line.split()
                if not fields or len(fields) > 2 or not all(f.isdigit() for f in fields):
                    continue
                i = int(fields[0])
                if i < count:
                    n = _length(i) if len(fields) == 1 else min(int(fields[1]), _length(i))
                    have[i] = max(have[i], n)
        else:
            written = part.stat().st_size
            for i in range(count):
                have[i] = max(0, min(_length(i), written - i * SEGMENT))
    else:
        part.unlink(missing_ok=True)
        listing.unlink(missing_ok=True)
    with open(part, "r+b" if part.exists() else "w+b") as fh:
        fh.truncate(size)

    def _line(i: int) -> str:
        if have[i] >= _length(i):
            return f"{i}\n"
        return f"{i} {have[i]}\n" if have[i] else ""

    with open(listing, "w", encoding="ascii") as fh:
        fh.write("".join(_line(i) for i in range(count)))

    todo = [i for i in range(count) if have[i] < _length(i)]
    lock = threading.Lock()
    stop = threading.Event()
    state = {"bytes": sum(have.values())}
    if progress:
        progress(state["bytes"], size)

    def _add(n: int) -> None:
        with lock:
            state["bytes"] += n
            if progress:
                progress(state["bytes"], size)

    def _request(i: int, first: bool = False):
        start = i * SEGMENT + have[i]
        resp = open_url(url, {"Range": f"bytes={start}-{i * SEGMENT + _length(i) - 1}"})
        if getattr(resp, "status", 200) != 206:
            resp.close()
            if first:
                raise _NoRanges()
            raise DownloadError(f"{dest.name}: the server stopped serving byte ranges")
        total = total_size(resp, start)
        if total is not None and total != size:
            resp.close()
            raise _WrongSize(f"{dest.name}: the file on the server is {total} bytes, expected {size}")
        return resp

    def _segment(fh, i: int, resp) -> None:
        tries = 0
        while True:
            try:
                if resp is None:
                    resp = _request(i)
                try:
                    fh.seek(i * SEGMENT + have[i])
                    while have[i] < _length(i):
                        if stop.is_set() or (cancel is not None and cancel.is_set()):
                            raise Cancelled()
                        buf = resp.read(min(CHUNK, _length(i) - have[i]))
                        if not buf:
                            raise DownloadError(f"{dest.name}: the connection closed early")
                        fh.write(buf)
                        have[i] += len(buf)
                        _add(len(buf))
                finally:
                    resp.close()
                    resp = None
                return
            except (Cancelled, _WrongSize):
                raise
            except (OSError, http.client.HTTPException, DownloadError):
                tries += 1
                if tries >= SEGMENT_TRIES:
                    raise
                time.sleep(tries)

    queue = iter(todo[1:])

    def _worker(i: int | None = None, resp=None) -> None:
        with open(part, "r+b") as fh:
            while True:
                if i is None:
                    with lock:
                        i = None if stop.is_set() else next(queue, None)
                    if i is None:
                        return
                try:
                    _segment(fh, i, resp)
                finally:
                    fh.flush()
                    with lock, open(listing, "a", encoding="ascii") as lf:
                        lf.write(_line(i))
                i, resp = None, None

    errors: list[BaseException] = []

    def _run(*args) -> None:
        try:
            _worker(*args)
        except BaseException as exc:  # noqa: BLE001 - handed to the caller below
            with lock:
                errors.append(exc)
            stop.set()

    if todo:
        # the first request also checks that the server serves byte ranges
        try:
            first = _request(todo[0], first=True)
        except _NoRanges:
            part.unlink(missing_ok=True)
            listing.unlink(missing_ok=True)
            raise
        threads = [threading.Thread(target=_run, args=(todo[0], first), daemon=True)]
        threads += [threading.Thread(target=_run, daemon=True) for _ in range(min(CONNECTIONS, len(todo)) - 1)]
        for t in threads:
            t.start()
        for t in threads:
            t.join()
    if errors:
        # the real failure, not the Cancelled of the threads stopped because of it
        raise next((e for e in errors if not isinstance(e, Cancelled)), errors[0])
    if any(have[i] < _length(i) for i in range(count)):
        raise DownloadError(f"{dest.name}: download incomplete; run the installer again to resume")
    if dest.exists():
        os.chmod(dest, 0o666)
        dest.unlink()
    part.rename(dest)
    listing.unlink(missing_ok=True)
    return dest


def download_url(
    url: str,
    dest: Path,
    progress: ProgressFn | None = None,
    cancel: threading.Event | None = None,
    expected_size: int | None = None,
) -> Path:
    """Resumable download of a plain URL (download server, GitHub release assets).

    Files of known size larger than one ``SEGMENT`` go over several connections
    (:func:`download_parallel`); others, and servers without byte ranges, over one.
    """
    if expected_size and expected_size > SEGMENT:
        try:
            return download_parallel(url, dest, expected_size, progress, cancel)
        except _NoRanges:
            pass

    def _open(offset: int):
        headers = {"Range": f"bytes={offset}-"} if offset else None
        try:
            return open_url(url, headers)
        except urllib.error.HTTPError as exc:
            if exc.code == 416 and offset:
                return open_url(url)
            raise

    return stream_to_file(_open, dest, progress, cancel, expected_size)
