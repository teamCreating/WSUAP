# SPDX-License-Identifier: GPL-3.0-only
"""Attribute sampled block entries to named Swift runtime functions in this iOS cache."""
from bisect import bisect_right
from collections import Counter
from dataclasses import dataclass
import struct

from phase_report import intervals, parse

CATEGORIES = ("arc", "allocation", "witness", "cast", "metadata", "access", "other_named", "unknown")


def category(name):
    name = name.lstrip(b"_").lower()
    if not name or name == b"<redacted>":
        return "unknown"
    if name.startswith(b"swift_"):
        if any(part in name for part in (b"retain", b"release", b"weak", b"unowned")):
            return "arc"
        if any(part in name for part in (b"witness", b"conform")):
            return "witness"
        if b"dynamiccast" in name:
            return "cast"
        if any(part in name for part in (b"metadata", b"gettype", b"getobjecttype", b"mangledname")):
            return "metadata"
        if b"alloc" in name:
            return "allocation"
        if name.startswith((b"swift_beginaccess", b"swift_endaccess")):
            return "access"
    return "other_named"


@dataclass
class RuntimeIndex:
    starts: list
    end: int
    names: dict

    def lookup(self, pc):
        slot = bisect_right(self.starts, pc) - 1
        if slot < 0 or pc >= self.end:
            return "unknown"
        return self.names.get(self.starts[slot], "unknown")


def read_file(path, offset, size):
    if offset < 0 or not 0 <= size <= 256 * 1024**2 or offset + size > path.stat().st_size:
        raise ValueError("Invalid dyld cache range")
    with path.open("rb") as stream:
        stream.seek(offset)
        data = stream.read(size)
    if len(data) != size:
        raise ValueError("Short cache read")
    return data


def runtime_index(sysroot):
    # Same arm64e cache layout as ioswine/dsc.hpp. Read only image metadata.
    directory = sysroot / "System/Cryptexes/OS/System/Library/Caches/com.apple.dyld"
    main = directory / "dyld_shared_cache_arm64e"
    header = read_file(main, 0, 0x1c8)
    if not header.startswith(b"dyld_v1") or b"arm64e" not in header[:16]:
        raise ValueError("Expected an arm64e dyld cache")
    offset, count = struct.unpack_from("<II", header, 0x1c0)
    entries = read_file(main, offset, 32 * count)
    with main.open("rb") as stream:
        for image, path in struct.iter_unpack("<Q16xI4x", entries):
            stream.seek(path)
            if stream.read(1024).partition(b"\0")[0].endswith(b"/libswiftCore.dylib"):
                break
        else:
            raise ValueError("Missing Swift runtime image")
    ranges = []
    for path in directory.glob(main.name + "*"):
        if not path.is_file() or path.stat().st_size < 0x140:
            continue
        header = read_file(path, 0, 0x140)
        if not header.startswith(b"dyld_v1"):
            continue
        offset, count = struct.unpack_from("<II", header, 0x138)
        if count > 512:
            raise ValueError("Invalid mapping table")
        entries = read_file(path, offset, 56 * count)
        for start, length, pos in struct.iter_unpack("<3Q32x", entries):
            ranges.append((start, start + length, pos, path))

    def read(addr, size):
        for lo, hi, pos, path in ranges:
            if lo <= addr and addr + size <= hi:
                return read_file(path, pos + addr - lo, size)
        raise ValueError("Missing cache mapping")

    header = read(image, 32)
    count, size = struct.unpack_from("<II", header, 16)
    if header[:4] != b"\xcf\xfa\xed\xfe" or size > 1 << 20:
        raise ValueError("Invalid Mach-O header")
    commands = read(image + 32, size)
    link = symbols = functions = code = None
    offset = 0
    for _ in range(count):
        kind, length = struct.unpack_from("<II", commands, offset)
        if length < 8 or offset + length > size:
            raise ValueError("Invalid load command")
        body = commands[offset + 8:offset + length]
        if kind == 0x19:  # LC_SEGMENT_64
            name, addr, _, filepos = struct.unpack_from("<16s3Q", body)
            if name.rstrip(b"\0") == b"__LINKEDIT":
                link = addr - filepos
            elif name.rstrip(b"\0") == b"__TEXT":
                sections, = struct.unpack_from("<I", body, 56)
                for n in range(sections):
                    label, first, span = struct.unpack_from("<16s16xQQ", body, 64 + 80 * n)
                    if label.rstrip(b"\0") == b"__text":
                        code = first, first + span
        elif kind == 2:
            symbols = struct.unpack_from("<4I", body)
        elif kind == 0x26:
            functions = struct.unpack_from("<II", body)
        offset += length
    if None in (link, functions, symbols, code):
        raise ValueError("Missing Swift function index")
    fun, size = functions
    starts = []
    delta = shift = 0
    for value in read(link + fun, size):
        delta |= (value & 127) << shift
        if value & 128:
            shift += 7
            if shift > 63:
                raise ValueError("Invalid function start delta")
            continue
        if not delta:
            break
        image += delta
        if code[0] <= image < code[1]:
            starts.append(image)
        delta = shift = 0
    if not starts or shift:
        raise ValueError("Invalid function start table")
    sym, count, strings, size = symbols
    table = read(link + strings, size)
    names = {}
    for pos, kind, section, addr in struct.iter_unpack("<IBBxxQ", read(link + sym, count * 16)):
        if not section or kind & 0x0e != 0x0e or not code[0] <= addr < code[1]:
            continue
        end = table.find(b"\0", pos, pos + 1024)
        if end <= pos:
            continue
        group = category(table[pos:end])
        if names.get(addr, "unknown") == "unknown" or group not in ("unknown", "other_named"):
            names[addr] = group
    return RuntimeIndex(starts, code[1], names)


def sample_rows(case, text, index):
    clean, readings, total = [], [], Counter()
    for line in text.splitlines():
        if line.startswith("iUWPGuestPC "):
            _, addr, image = line.split(maxsplit=2)
            pc = int(addr, 16)
            if not 0 <= pc < 1 << 64:
                raise ValueError("Invalid guest PC")
            if image.split("/")[-1] == "libswiftCore.dylib":
                total[index.lookup(pc)] += 1
            else:
                total["outside"] += 1
        else:
            clean.append(line)
            if line.startswith("iUWPFrame "):
                readings.append(total.copy())
    marks, state, font = parse("\n".join(clean), markers_only=True)
    list(intervals(case, marks, markers_only=True))  # validate every submission and input
    if not total:
        raise ValueError("No PC samples")
    downs = [i for i, m in enumerate(marks) if m.phase == "input"][::2]
    starts = [i for i, m in enumerate(marks) if m.phase == "compose"]
    ends = [i for i, m in enumerate(marks) if m.phase == "submit"]
    n = len(case["action"])
    for stage, frames in (("first", range(1, n + 1)), ("repeat", range(len(ends) - n, len(ends)))):
        for window in ("input_to_compose", "compose", "action"):
            if window == "action":
                pairs = [(downs[frames[0] - 1], ends[frames[-1]])]
            elif window == "input_to_compose":
                pairs = [(downs[j - 1], starts[j]) for j in frames]
            else:
                pairs = [(starts[j], ends[j]) for j in frames]
            hits = sum((readings[b] - readings[a] for a, b in pairs), Counter())
            ms = sum(marks[b].ns - marks[a].ns for a, b in pairs) / 1e6
            row = dict(case=case["name"], phase=stage, window=window, state_warnings=state,
                       font_warnings=font, wall_ms=f"{ms:.3f}", samples=hits.total(),
                       runtime_samples=hits.total() - hits["outside"])
            for key in CATEGORIES:
                row[key] = hits[key]
                row[key + "_est_ms"] = f"{ms * hits[key] / hits.total():.3f}" if hits else ""
            yield row
