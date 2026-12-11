#!/usr/bin/env python3
# ps2_memcard.py: moves saves between an 8 MB PS2 memory card image (.ps2, as PCSX2 keeps its cards) and a port's
# memory card folder (libmc's host folder, docs/specs/libraries.md section 7: <user folder>/.../mc0, a save per folder).
#
# Copyright (c) The Bozos. MIT licence (see LICENSE at the repository root). Standard library only. Written from the
# card's published layout (superblock, two-level FAT, 512-byte directory entries, 16 spare bytes of ECC per page); no
# emulator's or other tool's code.
#
#   ps2_memcard.py list   <card.ps2 | card folder>                  the saves, their files and sizes
#   ps2_memcard.py import <card.ps2> <card folder> [--save NAME ...] [--replace]
#                         the card's saves (or the ones named) copied into the port's card folder; a save already
#                         there is kept unless --replace (the old one is moved beside the folder first)
#   ps2_memcard.py export <card folder> <card.ps2> [--save NAME ...] [--into]
#                         the folder's saves (or the ones named) written as a new formatted card; with --into, added
#                         to the card's own saves (a save of the same name replaced); an existing card file is kept
#                         as <card>.bak first
#   ps2_memcard.py check  <card.ps2>                                 the card read whole, every page's ECC checked
#   ps2_memcard.py selftest                                          builds, reads back and compares sample cards
#
# A card's dates are the console's clock, Japan time (UTC+9); a folder's are its files' modification times. The same
# saves give the same card bytes as the engine's runtime/libs/mc_image.cpp (the settings window's Memory cards tab).
"""Moves saves between a PS2 memory card image (.ps2) and a BozoEngine port's memory card folder."""

import argparse
import datetime
import os
import shutil
import struct
import sys
import tempfile

PAGE = 512  # data bytes in a page
SPARE = 16  # its spare bytes: 12 of ECC (3 per 128 bytes), then 4 zero
RAW_PAGE = PAGE + SPARE
PAGES_PER_CLUSTER = 2
CLUSTER = PAGE * PAGES_PER_CLUSTER
PAGES_PER_BLOCK = 16
CLUSTERS = 8192  # 8 MB
CARD_BYTES = CLUSTERS * PAGES_PER_CLUSTER * RAW_PAGE  # 8,650,752: the card with its spare bytes
MAGIC = b"Sony PS2 Memory Card Format "
VERSION = b"1.2.0.0"
# A newly formatted card's layout: the indirect FAT cluster (8) lists the 32 FAT clusters (9 to 40); files from 41
# (alloc_offset) on, 8135 clusters (alloc_end); the last two blocks are the backup blocks (1022 erased, 1023 zero).
IFC_CLUSTER = 8
FAT_CLUSTERS = list(range(9, 41))
ALLOC_OFFSET = 41
ALLOC_END = 8135
BACKUP_BLOCKS = (1023, 1022)
CARD_TYPE, CARD_FLAGS = 2, 0x2B

FAT_FREE = 0x7FFFFFFF
FAT_LAST = 0xFFFFFFFF
FAT_USED = 0x80000000

MODE_READ, MODE_WRITE, MODE_EXECUTE = 0x0001, 0x0002, 0x0004
MODE_FILE, MODE_DIR, MODE_EXISTS = 0x0010, 0x0020, 0x8000
DIR_MODE = 0x8427   # a save's folder, and "." and ".."
FILE_MODE = 0x8417  # a save's file
ROOT_PARENT_MODE = 0xA426  # the root's ".."
JST = datetime.timezone(datetime.timedelta(hours=9))


# ---- ECC: 3 bytes per 128 data bytes, in the page's spare bytes ----
# Column parity: bits 0, 1, 2 are the parities of the byte's bits (0, 2, 4, 6), (0, 1, 4, 5), (0, 1, 2, 3) over the
# chunk, bits 4, 5, 6 those of (1, 3, 5, 7), (2, 3, 6, 7), (4, 5, 6, 7); line parities: the indices of the bytes with an
# odd number of set bits, xored as they are (line parity 1) and inverted (line parity 0). All start at 0x77, 0x7F, 0x7F.

def _column_bits(c):
    p = [bin(c & m).count("1") & 1 for m in (0x55, 0xAA, 0x33, 0xCC, 0x0F, 0xF0)]
    return p[0] | p[2] << 1 | p[4] << 2 | p[1] << 4 | p[3] << 5 | p[5] << 6


_COLUMN = [_column_bits(c) for c in range(256)]
_ODD = [bin(c).count("1") & 1 for c in range(256)]


def chunk_ecc(chunk):
    column, line0, line1 = 0x77, 0x7F, 0x7F
    for i, c in enumerate(chunk):
        column ^= _COLUMN[c]
        if _ODD[c]:
            line0 ^= ~i & 0x7F
            line1 ^= i
    return bytes((column, line0 & 0x7F, line1 & 0x7F))


def page_spare(data):
    return b"".join(chunk_ecc(data[i:i + 128]) for i in range(0, PAGE, 128)) + b"\0" * 4


# ---- What a card or a folder holds ----

class Entry:
    """A file (data) or a folder (children) of a save, or a save itself (a folder in the card's root)."""

    def __init__(self, name, data=None, children=None, mode=None, created=None, modified=None, attr=0):
        self.name = name
        self.data = data
        self.children = children
        self.mode = mode if mode is not None else (DIR_MODE if children is not None else FILE_MODE)
        now = datetime.datetime.now(JST).replace(microsecond=0)
        self.created = created or now
        self.modified = modified or self.created
        self.attr = attr

    @property
    def is_dir(self):
        return self.children is not None

    def size(self):
        return sum(c.size() for c in self.children) if self.is_dir else len(self.data)


def _time_bytes(when):
    when = when.astimezone(JST)
    return struct.pack("<BBBBBBH", 0, when.second, when.minute, when.hour, when.day, when.month, when.year)


def _time_from(raw):
    _, second, minute, hour, day, month, year = struct.unpack("<BBBBBBH", raw)
    try:
        return datetime.datetime(year, month, day, hour, minute, second, tzinfo=JST)
    except ValueError:
        return datetime.datetime(2000, 1, 1, tzinfo=JST)


# ---- Reading a card ----

class CardError(Exception):
    pass


def read_card(path, check_ecc=False):
    """The card's saves (the root's folders and files, in their order), and, with check_ecc, the pages whose ECC is wrong."""
    raw = open(path, "rb").read()
    if len(raw) != CARD_BYTES:
        raise CardError(f"{path}: {len(raw)} bytes, not an 8 MB card with its ECC ({CARD_BYTES} bytes)")

    def page(n):
        return raw[n * RAW_PAGE:n * RAW_PAGE + PAGE]

    bad = []
    if check_ecc:
        # Page 1 (the superblock cluster's second page) left out: PCSX2's own cards keep bytes there under the ECC of
        # an empty page, and nothing reads it.
        for n in range(2, CLUSTERS * PAGES_PER_CLUSTER):
            spare = raw[n * RAW_PAGE + PAGE:n * RAW_PAGE + RAW_PAGE]
            if spare != b"\xff" * SPARE and spare[:12] != page_spare(page(n))[:12]:
                bad.append(n)

    super_block = page(0)
    if not super_block.startswith(MAGIC):
        raise CardError(f"{path}: not a formatted PS2 card (no superblock)")
    page_len, per_cluster = struct.unpack_from("<HH", super_block, 0x28)
    if page_len != PAGE or per_cluster != PAGES_PER_CLUSTER:
        raise CardError(f"{path}: pages of {page_len} bytes, {per_cluster} a cluster: not supported")
    alloc_offset, alloc_end, root_cluster = struct.unpack_from("<III", super_block, 0x34)
    ifc = [c for c in struct.unpack_from("<32I", super_block, 0x50) if c not in (0, FAT_LAST)] or [IFC_CLUSTER]

    def cluster(c):
        return page(c * PAGES_PER_CLUSTER) + page(c * PAGES_PER_CLUSTER + 1)

    fat_clusters = []
    for c in ifc:
        fat_clusters += [f for f in struct.unpack_from("<256I", cluster(c)) if f != FAT_LAST]

    def fat(n):
        if n // 256 >= len(fat_clusters):
            raise CardError(f"{path}: FAT entry {n} past the FAT")
        return struct.unpack_from("<I", cluster(fat_clusters[n // 256]), (n % 256) * 4)[0]

    def chain(first):
        out, seen = [], set()
        c = first
        while True:
            if c in seen or c >= alloc_end:
                raise CardError(f"{path}: broken cluster chain from {first}")
            seen.add(c)
            out.append(c)
            value = fat(c)
            if value == FAT_LAST:
                return out
            if not value & FAT_USED:
                raise CardError(f"{path}: chain from {first} runs into a free cluster")
            c = value & 0x7FFFFFFF

    def read_bytes(first, length):
        data = b"".join(cluster(alloc_offset + c) for c in chain(first))
        return data[:length]

    def read_dir(first, count):
        data = read_bytes(first, count * 512)
        return [data[i * 512:(i + 1) * 512] for i in range(count)]

    def entry_of(e):
        mode, _, length = struct.unpack_from("<HHI", e, 0)
        first = struct.unpack_from("<I", e, 0x10)[0]
        attr = struct.unpack_from("<I", e, 0x20)[0]
        name = e[0x40:0x60].split(b"\0")[0].decode("ascii", "replace")
        return mode, length, first, attr, name, _time_from(e[8:16]), _time_from(e[0x18:0x20])

    def walk(first, count, depth):
        out = []
        for e in read_dir(first, count)[2:]:
            mode, length, first_cluster, attr, name, created, modified = entry_of(e)
            if not mode & MODE_EXISTS:
                continue
            if mode & MODE_DIR:
                if depth > 8:
                    raise CardError(f"{path}: folders nested too deep")
                children = walk(first_cluster, length, depth + 1) if length > 2 else []
                out.append(Entry(name, children=children, mode=mode, created=created, modified=modified, attr=attr))
            else:
                data = read_bytes(first_cluster, length) if length else b""
                out.append(Entry(name, data=data, mode=mode, created=created, modified=modified, attr=attr))
        return out

    root = read_dir(root_cluster, 1)[0]
    root_count = struct.unpack_from("<I", root, 4)[0]
    return walk(root_cluster, root_count, 0), bad


# ---- Writing a card ----

def build_card(saves):
    """A newly formatted card holding these saves (folders, or files, in the root), as bytes with their ECC."""
    clusters = [bytearray(CLUSTER) for _ in range(CLUSTERS)]
    fat = [FAT_FREE] * ALLOC_END + [FAT_LAST] * (len(FAT_CLUSTERS) * 256 - ALLOC_END)
    next_free = [0]

    def allocate(data):
        count = max(1, -(-len(data) // CLUSTER))
        first = next_free[0]
        if first + count > ALLOC_END:
            raise CardError("the saves do not fit on an 8 MB card")
        next_free[0] += count
        for i in range(count):
            n = first + i
            clusters[ALLOC_OFFSET + n][:] = data[i * CLUSTER:(i + 1) * CLUSTER].ljust(CLUSTER, b"\0")
            fat[n] = FAT_LAST if i == count - 1 else FAT_USED | (n + 1)
        return first

    def dir_entry(mode, length, first, parent_index, name, created, modified, attr=0):
        e = bytearray(512)
        struct.pack_into("<HHI", e, 0, mode, 0, length)
        e[8:16] = _time_bytes(created)
        struct.pack_into("<II", e, 0x10, first, parent_index)
        e[0x18:0x20] = _time_bytes(modified)
        struct.pack_into("<I", e, 0x20, attr)
        encoded = name.encode("ascii", "replace")[:31]
        e[0x40:0x40 + len(encoded)] = encoded
        return bytes(e)

    def write_dir(folder, own_index, parent_mode, first):
        """The folder's entries (".", "..", then its children) written from cluster `first` (reserved by the caller)."""
        entries = [dir_entry(DIR_MODE, 0, 0, own_index, ".", folder.created, folder.modified),
                   dir_entry(parent_mode, 0, 0, 0, "..", folder.created, folder.modified)]
        for index, child in enumerate(folder.children, start=2):
            if child.is_dir:
                count = len(child.children) + 2
                child_first = allocate(b"\0" * (count * 512))
                write_dir(child, index, DIR_MODE, child_first)
                entries.append(dir_entry(child.mode, count, child_first, 0, child.name, child.created, child.modified,
                                         child.attr))
            else:
                child_first = allocate(child.data) if child.data else FAT_LAST
                entries.append(dir_entry(child.mode, len(child.data), child_first, 0, child.name, child.created,
                                         child.modified, child.attr))
        data = b"".join(entries)
        count = -(-len(data) // CLUSTER)
        for i in range(count):
            clusters[ALLOC_OFFSET + first + i][:] = data[i * CLUSTER:(i + 1) * CLUSTER].ljust(CLUSTER, b"\0")

    # The root's dates: the latest save's (the same saves give the same bytes, the engine's mc_image.cpp included).
    latest = max((s.modified for s in saves), default=None)
    root = Entry("", children=list(saves), created=latest, modified=latest)
    root_count = len(root.children) + 2
    root_first = allocate(b"\0" * (root_count * 512))
    write_dir(root, 0, ROOT_PARENT_MODE, root_first)
    root_entry = dir_entry(DIR_MODE, root_count, 0, 0, ".", root.created, root.modified)
    clusters[ALLOC_OFFSET + root_first][:512] = root_entry

    # The superblock (cluster 0), the indirect FAT cluster, the FAT.
    sb = bytearray(CLUSTER)
    sb[0:len(MAGIC)] = MAGIC
    sb[len(MAGIC):len(MAGIC) + len(VERSION)] = VERSION
    struct.pack_into("<HHHH", sb, 0x28, PAGE, PAGES_PER_CLUSTER, PAGES_PER_BLOCK, 0xFF00)
    struct.pack_into("<IIIIII", sb, 0x30, CLUSTERS, ALLOC_OFFSET, ALLOC_END, 0, *BACKUP_BLOCKS)
    struct.pack_into("<32I", sb, 0x50, IFC_CLUSTER, *([0] * 31))
    struct.pack_into("<32i", sb, 0xD0, *([-1] * 32))
    sb[0x150], sb[0x151] = CARD_TYPE, CARD_FLAGS
    clusters[0][:] = sb
    ifc = struct.pack("<256I", *(FAT_CLUSTERS + [FAT_LAST] * (256 - len(FAT_CLUSTERS))))
    clusters[IFC_CLUSTER][:] = ifc
    for i, c in enumerate(FAT_CLUSTERS):
        clusters[c][:] = struct.pack("<256I", *fat[i * 256:(i + 1) * 256])

    out = bytearray()
    erased = range(BACKUP_BLOCKS[1] * PAGES_PER_BLOCK, (BACKUP_BLOCKS[1] + 1) * PAGES_PER_BLOCK)
    zero_spare = page_spare(b"\0" * PAGE)
    for c in range(CLUSTERS):
        for half in range(PAGES_PER_CLUSTER):
            n = c * PAGES_PER_CLUSTER + half
            data = bytes(clusters[c][half * PAGE:(half + 1) * PAGE])
            if n in erased:
                out += b"\xff" * RAW_PAGE
            else:
                out += data + (zero_spare if not any(data) else page_spare(data))
    return bytes(out)


# ---- A port's card folder ----

def _when(path):
    return datetime.datetime.fromtimestamp(os.path.getmtime(path), tz=datetime.timezone.utc).replace(microsecond=0)


def read_folder(folder, only=None):
    def walk(path):
        out = []
        # In the order the engine's card lists them (McCard on a Linux host: write time, then name).
        for name in sorted(os.listdir(path), key=lambda n: (os.stat(os.path.join(path, n)).st_mtime_ns, n)):
            full = os.path.join(path, name)
            if os.path.isdir(full):
                out.append(Entry(name, children=walk(full), created=_when(full), modified=_when(full)))
            else:
                out.append(Entry(name, data=open(full, "rb").read(), created=_when(full), modified=_when(full)))
        return out

    if not os.path.isdir(folder):
        raise CardError(f"{folder}: no such folder")
    saves = walk(folder)
    return [s for s in saves if not only or s.name in only]


def write_save(entry, path):
    stamp = entry.modified.timestamp()
    if entry.is_dir:
        os.makedirs(path, exist_ok=True)
        for child in entry.children:
            write_save(child, os.path.join(path, child.name))
    else:
        with open(path, "wb") as f:
            f.write(entry.data)
    os.utime(path, (stamp, stamp))


def _safe_name(name):
    if not name or name in (".", "..") or "/" in name or "\\" in name or "\0" in name:
        raise CardError(f"a save's name the host can't take: {name!r}")
    return name


# ---- Commands ----

def describe(saves):
    for save in saves:
        if save.is_dir:
            print(f"{save.name}/  {save.size():,} bytes, {len(save.children)} files, "
                  f"modified {save.modified.astimezone(JST):%Y-%m-%d %H:%M} (JST)")
            for child in save.children:
                kind = "/" if child.is_dir else ""
                print(f"    {child.name}{kind}  {child.size():,} bytes")
        else:
            print(f"{save.name}  {save.size():,} bytes (a file in the root)")


def cmd_list(args):
    if os.path.isdir(args.source):
        saves = read_folder(args.source)
    else:
        saves, _ = read_card(args.source)
    describe(saves)
    print(f"{len(saves)} save(s)")


def cmd_check(args):
    saves, bad = read_card(args.card, check_ecc=True)
    print(f"{len(saves)} save(s), {sum(s.size() for s in saves):,} bytes; pages with a wrong ECC: {len(bad)}")
    return 1 if bad else 0


def cmd_import(args):
    saves, _ = read_card(args.card)
    if args.save:
        missing = set(args.save) - {s.name for s in saves}
        if missing:
            raise CardError(f"not on the card: {', '.join(sorted(missing))}")
        saves = [s for s in saves if s.name in args.save]
    os.makedirs(args.folder, exist_ok=True)
    stamp = datetime.datetime.now().strftime("%Y%m%d-%H%M%S")
    backup = os.path.abspath(args.folder).rstrip(os.sep) + f".backup-{stamp}"
    for save in saves:
        target = os.path.join(args.folder, _safe_name(save.name))
        if os.path.exists(target):
            if not args.replace:
                print(f"kept (already there, --replace to replace it): {save.name}")
                continue
            os.makedirs(backup, exist_ok=True)
            shutil.move(target, os.path.join(backup, save.name))
            print(f"the old {save.name} moved to {backup}")
        write_save(save, target)
        print(f"imported: {save.name} ({save.size():,} bytes)")


def cmd_export(args):
    saves = read_folder(args.folder, args.save)
    if args.save:
        missing = set(args.save) - {s.name for s in saves}
        if missing:
            raise CardError(f"not in the folder: {', '.join(sorted(missing))}")
    if args.into and os.path.exists(args.card):
        kept, _ = read_card(args.card)
        names = {s.name for s in saves}
        saves = [s for s in kept if s.name not in names] + saves
    image = build_card(saves)
    if os.path.exists(args.card):
        shutil.copy2(args.card, args.card + ".bak")
        print(f"the card as it was: {args.card}.bak")
    with open(args.card, "wb") as f:
        f.write(image)
    print(f"written: {args.card}, {len(saves)} save(s)")
    describe(saves)


def _same(a, b):
    """The same saves and files with the same bytes, whatever their order (a folder has none)."""
    if len(a) != len(b):
        return False
    for x, y in zip(sorted(a, key=lambda e: e.name), sorted(b, key=lambda e: e.name)):
        if x.name != y.name or x.is_dir != y.is_dir:
            return False
        if x.is_dir and not _same(x.children, y.children):
            return False
        if not x.is_dir and x.data != y.data:
            return False
    return True


def cmd_selftest(args):
    """Cards built from sample saves, read back, checked page by page, and through a folder and back."""
    when = datetime.datetime(2026, 12, 6, 3, 0, 8, tzinfo=JST)
    sample = [
        Entry("BESAMPLE-00001", children=[Entry("icon.sys", data=bytes(range(256)) * 4, created=when),
                                          Entry("normal.ico", data=os.urandom(26802), created=when),
                                          Entry("BESAMPLE-00001", data=os.urandom(273408), created=when)],
              created=when),
        Entry("BESAMPLE-00002", children=[Entry("empty", data=b"", created=when),
                                          Entry("sub", children=[Entry("deep", data=b"x" * 3000)])], created=when),
    ]
    failures = 0
    image = build_card(sample)
    with tempfile.TemporaryDirectory() as tmp:
        card = os.path.join(tmp, "a.ps2")
        open(card, "wb").write(image)
        saves, bad = read_card(card, check_ecc=True)
        if bad or not _same(saves, sample):
            failures += 1
            print(f"FAIL: the built card read back differs (bad ECC pages: {len(bad)})")
        if saves[0].created != when:
            failures += 1
            print("FAIL: a save's date")
        folder = os.path.join(tmp, "mc0")
        for save in saves:
            write_save(save, os.path.join(folder, save.name))
        again = read_folder(folder)
        if not _same(again, sample):
            failures += 1
            print("FAIL: card to folder and back")
        if build_card(again) != build_card(read_folder(folder)):
            failures += 1
            print("FAIL: the same folder gives two cards")
        too_big = [Entry("BIG", children=[Entry("f", data=b"\0" * (CLUSTER * ALLOC_END))])]
        try:
            build_card(too_big)
            failures += 1
            print("FAIL: an oversized save was taken")
        except CardError:
            pass
    print("selftest: " + ("all passed" if not failures else f"{failures} failure(s)"))
    return 1 if failures else 0


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    sub = parser.add_subparsers(dest="command", required=True)
    p = sub.add_parser("list", help="a card's or a folder's saves")
    p.add_argument("source")
    p.set_defaults(run=cmd_list)
    p = sub.add_parser("check", help="read a card whole and check every page's ECC")
    p.add_argument("card")
    p.set_defaults(run=cmd_check)
    p = sub.add_parser("import", help="a card's saves into a port's card folder")
    p.add_argument("card")
    p.add_argument("folder")
    p.add_argument("--save", action="append", help="only this save (repeat for more)")
    p.add_argument("--replace", action="store_true", help="replace a save already in the folder (moved aside first)")
    p.set_defaults(run=cmd_import)
    p = sub.add_parser("export", help="a port's card folder written as a card")
    p.add_argument("folder")
    p.add_argument("card")
    p.add_argument("--save", action="append", help="only this save (repeat for more)")
    p.add_argument("--into", action="store_true", help="keep the card's other saves")
    p.set_defaults(run=cmd_export)
    p = sub.add_parser("selftest", help="build, read back and compare sample cards")
    p.set_defaults(run=cmd_selftest)
    args = parser.parse_args()
    try:
        return args.run(args) or 0
    except CardError as e:
        print(f"error: {e}", file=sys.stderr)
        return 2


if __name__ == "__main__":
    sys.exit(main())
