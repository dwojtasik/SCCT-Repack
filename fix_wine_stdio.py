#!/usr/bin/env python3

"""
fix_wine_stdio
~~~~~~~~~~~~~~
Makes the PyInstaller EXEs start on Wine 9.0 when their output goes to a file or to
/dev/null (a program started from a file manager, a launcher's log).

There, Wine gives the program a standard output handle that says it is a disk file but
fails GetFileInformationByHandle, and Python 3.13 stops while it starts ("Failed to start
embedded python interpreter!": init_sys_streams, WinError 6). On Windows a program gets no
such handle.

The fix is a few instructions run before the bootloader's own start: each standard handle
that is a disk file and fails GetFileInformationByHandle is set to none (SetStdHandle(id,
NULL)), so Python starts with that stream as None, as for a windowed program on Windows.
Working handles are left alone, so nothing changes on Windows.

The code goes into the padding between the bootloader's functions in .text (pieces joined by
jumps): no new section, the file keeps its size and its PyInstaller archive. The entry point
stays where it is (Control Flow Guard lets Windows start the program only there): its first
two instructions (MSVC's mainCRTStartup: sub rsp, N; call __security_init_cookie) become a
jump to the stub, which runs them after its own work and goes back. It calls the bootloader's
own imports (KERNEL32: GetStdHandle, GetFileType, GetFileInformationByHandle, SetStdHandle).
x64 EXEs only; a patched EXE is left as it is.

Usage: fix_wine_stdio.py EXE [EXE ...]

:copyright: (c) 2026 by Dominik Wojtasik.
:license: MIT, see LICENSE for more details.
"""

from __future__ import annotations

import re
import struct
import sys
from pathlib import Path

import pefile

IMPORTS = ("GetStdHandle", "GetFileType", "GetFileInformationByHandle", "SetStdHandle")
# The stub's first instructions (push rbx; push rsi; sub rsp, 88h): a patched EXE starts with them.
PROLOGUE = bytes.fromhex("5356 4881EC88000000")
MIN_CAVE = 12   # int3 padding used (one int3 left on each side)


def _program(entry_code: bytes, cookie: int, resume: int) -> list[tuple]:
    """The stub as (label, bytes, fixup): fixup = None, ("iat", import) or ("to", label or rva).
    entry_code: the entry's sub rsp, N (run here, after the stub's work); cookie: the rva its
    call goes to; resume: where the entry goes on."""
    return [
        (None, PROLOGUE, None),                            # push rbx; push rsi; sub rsp, 88h (aligned;
                                                           # +20h: the file information)
        (None, bytes.fromhex("BEF6FFFFFF"), None),         # mov esi, -10 (STD_INPUT_HANDLE)
        ("loop", bytes.fromhex("89F1"), None),             # mov ecx, esi
        (None, bytes.fromhex("FF15"), ("iat", "GetStdHandle")),
        (None, bytes.fromhex("4889C3"), None),             # mov rbx, rax
        (None, bytes.fromhex("488D4301"), None),           # lea rax, [rbx+1]
        (None, bytes.fromhex("4883F801"), None),           # cmp rax, 1 (none or INVALID_HANDLE_VALUE)
        (None, bytes.fromhex("0F86"), ("to", "next")),    # jbe next
        (None, bytes.fromhex("4889D9"), None),             # mov rcx, rbx
        (None, bytes.fromhex("FF15"), ("iat", "GetFileType")),
        (None, bytes.fromhex("83F801"), None),             # cmp eax, FILE_TYPE_DISK
        (None, bytes.fromhex("0F85"), ("to", "next")),    # jne next
        (None, bytes.fromhex("4889D9"), None),             # mov rcx, rbx
        (None, bytes.fromhex("488D542420"), None),         # lea rdx, [rsp+20h]
        (None, bytes.fromhex("FF15"), ("iat", "GetFileInformationByHandle")),
        (None, bytes.fromhex("85C0"), None),               # test eax, eax
        (None, bytes.fromhex("0F85"), ("to", "next")),    # jnz next (a working file)
        (None, bytes.fromhex("89F1"), None),               # mov ecx, esi
        (None, bytes.fromhex("31D2"), None),               # xor edx, edx
        (None, bytes.fromhex("FF15"), ("iat", "SetStdHandle")),   # SetStdHandle(id, NULL)
        ("next", bytes.fromhex("FFCE"), None),             # dec esi
        (None, bytes.fromhex("83FEF4"), None),             # cmp esi, -12 (STD_ERROR_HANDLE)
        (None, bytes.fromhex("0F8D"), ("to", "loop")),    # jge loop
        (None, bytes.fromhex("4881C488000000"), None),     # add rsp, 88h
        (None, bytes.fromhex("5E"), None),                 # pop rsi
        (None, bytes.fromhex("5B"), None),                 # pop rbx
        (None, entry_code, None),                          # the entry's own: sub rsp, N
        (None, bytes.fromhex("E8"), ("to", cookie)),       #   call __security_init_cookie
        (None, bytes.fromhex("E9"), ("to", resume)),       # back to the entry, after those two
    ]


def _size(ins: tuple) -> int:
    return len(ins[1]) + (4 if ins[2] else 0)


def patch(path: Path) -> str:
    data = bytearray(path.read_bytes())
    pe = pefile.PE(data=bytes(data))
    if pe.FILE_HEADER.Machine != pefile.MACHINE_TYPE["IMAGE_FILE_MACHINE_AMD64"]:
        return "not x64, left as it is"
    entry = pe.OPTIONAL_HEADER.AddressOfEntryPoint
    head = pe.get_data(entry, 9)
    if head[0] == 0xE9:
        stub = entry + 5 + struct.unpack_from("<i", head, 1)[0]
        if pe.get_data(stub, len(PROLOGUE)) == PROLOGUE:
            return "already patched"
    if head[:3] != bytes.fromhex("4883EC") or head[4] != 0xE8:   # sub rsp, imm8; call rel32
        raise RuntimeError(f"entry point not as expected ({head.hex(' ')})")
    cookie = entry + 9 + struct.unpack_from("<i", head, 5)[0]
    iat: dict[str, int] = {}
    for d in getattr(pe, "DIRECTORY_ENTRY_IMPORT", []):
        if d.dll.lower() == b"kernel32.dll":
            for i in d.imports:
                if i.name and i.name.decode() in IMPORTS:
                    iat[i.name.decode()] = i.address - pe.OPTIONAL_HEADER.ImageBase
    missing = [n for n in IMPORTS if n not in iat]
    if missing:
        raise RuntimeError(f"KERNEL32 imports missing: {', '.join(missing)}")
    text = next(s for s in pe.sections if s.Name.rstrip(b"\0") == b".text")
    body = text.get_data()[: min(text.Misc_VirtualSize, text.SizeOfRawData)]
    pe.parse_data_directories([pefile.DIRECTORY_ENTRY["IMAGE_DIRECTORY_ENTRY_EXCEPTION"]])
    funcs = [(e.struct.BeginAddress, e.struct.EndAddress) for e in getattr(pe, "DIRECTORY_ENTRY_EXCEPTION", [])]
    caves = [   # (padding between functions: outside every function's range in .pdata)
        (rva, size)
        for m in re.finditer(rb"\xcc{%d,}" % (MIN_CAVE + 2), body)
        for rva, size in [(text.VirtualAddress + m.start() + 1, m.end() - m.start() - 2)]
        if not any(b < rva + size and rva < e for b, e in funcs)
    ]

    # Lay the instructions out in the caves; a piece that is not the last ends with a jmp rel32
    # to the next cave (room for it is kept in each piece).
    prog = _program(head[:4], cookie, entry + 9)
    placed: list[tuple[int, tuple]] = []   # (rva, instruction)
    links: list[tuple[int, int]] = []      # (rva of a jmp, target rva)
    labels: dict[str, int] = {}
    ci = 0
    pos, room = caves[0] if caves else (0, 0)
    for k, ins in enumerate(prog):
        need = _size(ins) + (0 if k == len(prog) - 1 else 5)
        while room < need:
            ci += 1
            if ci >= len(caves):
                raise RuntimeError("not enough padding in .text for the stub")
            if placed:
                links.append((pos, caves[ci][0]))
            pos, room = caves[ci]
        if ins[0]:
            labels[ins[0]] = pos
        placed.append((pos, ins))
        pos += _size(ins)
        room -= _size(ins)

    def put(rva: int, raw: bytes) -> None:
        off = pe.get_offset_from_rva(rva)
        data[off : off + len(raw)] = raw

    for rva, (_, code, fix) in placed:
        raw = bytearray(code)
        if fix:
            kind, to = fix
            target = iat[to] if kind == "iat" else labels[to] if isinstance(to, str) else to
            raw += struct.pack("<i", target - (rva + len(code) + 4))
        put(rva, bytes(raw))
    for rva, target in links:
        put(rva, b"\xE9" + struct.pack("<i", target - (rva + 5)))

    # The entry: a jump to the stub in place of its first two instructions (the 4 bytes left: int3).
    put(entry, b"\xE9" + struct.pack("<i", placed[0][0] - (entry + 5)) + b"\xCC" * 4)
    # The checksum (the rest of the file as it was).
    opt = pe.OPTIONAL_HEADER.get_file_offset()
    struct.pack_into("<I", data, opt + 64, 0)
    struct.pack_into("<I", data, opt + 64, pefile.PE(data=bytes(data), fast_load=True).generate_checksum())
    path.write_bytes(bytes(data))
    return f"patched ({len(links) + 1} pieces, entry {entry:#x} jumps to {placed[0][0]:#x})"


def main(argv: list[str]) -> int:
    if not argv:
        print("usage: fix_wine_stdio.py EXE [EXE ...]")
        return 2
    rc = 0
    for name in argv:
        try:
            print(f"{name}: {patch(Path(name))}")
        except (OSError, RuntimeError, pefile.PEFormatError, StopIteration) as exc:
            print(f"{name}: NOT patched: {exc}")
            rc = 1
    return rc


if __name__ == "__main__":
    raise SystemExit(main(sys.argv[1:]))
