"""ps2mc.py: a minimal PS2 memory card (8 MB, ECC) writer: add one save directory to a formatted card image.
(From TLOTR_TTA_Recomp's build/scratch; here its entries dated from the save folder's time, as the port dates them.)

    ps2mc.py check <card.ps2>                      ECC of every written page against the stored bytes
    ps2mc.py list <card.ps2>                       the root directory
    ps2mc.py extract <card.ps2> <name> <out dir>   a save directory's files (and its directory entries, raw)
    ps2mc.py add <card.ps2> <out.ps2> <host dir>   a copy of the card with <host dir> as a save directory
"""
import os
import struct
import sys
import time

PAGE, SPARE = 512, 16
RAW = PAGE + SPARE


def popcount(v):
    return bin(v).count("1")


PARITY = [popcount(b) & 1 for b in range(256)]
CPMASKS = [0x55, 0x33, 0x0F, 0x00, 0xAA, 0xCC, 0xF0]
COLUMN = [sum(PARITY[b & m] << i for i, m in enumerate(CPMASKS)) for b in range(256)]


def ecc128(chunk):
    cp, lp0, lp1 = 0x77, 0x7F, 0x7F
    for i, b in enumerate(chunk):
        cp ^= COLUMN[b]
        if PARITY[b]:
            lp0 ^= ~i
            lp1 ^= i
    return bytes([cp & 0xFF, lp0 & 0x7F, lp1 & 0xFF])


def page_ecc(data):
    return b"".join(ecc128(data[k:k + 128]) for k in range(0, PAGE, 128)) + b"\0" * (SPARE - 12)


class Card:
    def __init__(self, path):
        self.raw = bytearray(open(path, "rb").read())
        sb = self.page(0)
        assert sb[:28] == b"Sony PS2 Memory Card Format ", "not a formatted card"
        (self.page_len, self.ppc, self.ppb, _, self.clusters, self.alloc_offset, self.alloc_end, self.root_cluster,
         self.backup1, self.backup2) = struct.unpack_from("<4H6I", sb, 0x28)
        self.ifc = struct.unpack_from("<32I", sb, 0x50)
        self.csize = self.page_len * self.ppc
        self.fat_per_cluster = self.csize // 4

    def page(self, n):
        return bytes(self.raw[n * RAW:n * RAW + PAGE])

    def write_page(self, n, data):
        assert len(data) == PAGE
        self.raw[n * RAW:n * RAW + PAGE] = data
        self.raw[n * RAW + PAGE:n * RAW + RAW] = page_ecc(data)

    def cluster(self, c):  # absolute cluster
        return b"".join(self.page(c * self.ppc + k) for k in range(self.ppc))

    def write_cluster(self, c, data):
        for k in range(self.ppc):
            self.write_page(c * self.ppc + k, data[k * self.page_len:(k + 1) * self.page_len])

    def fat_location(self, n):  # n: relative cluster -> (absolute FAT cluster, index)
        entry = n % self.fat_per_cluster
        fat_index = n // self.fat_per_cluster
        ifc_index = fat_index // self.fat_per_cluster
        fat_cluster = struct.unpack_from("<I", self.cluster(self.ifc[ifc_index]), (fat_index % self.fat_per_cluster) * 4)[0]
        return fat_cluster, entry

    def fat(self, n):
        c, i = self.fat_location(n)
        return struct.unpack_from("<I", self.cluster(c), i * 4)[0]

    def set_fat(self, n, v):
        c, i = self.fat_location(n)
        data = bytearray(self.cluster(c))
        struct.pack_into("<I", data, i * 4, v)
        self.write_cluster(c, bytes(data))

    def chain(self, first):
        out, c = [], first
        while True:
            out.append(c)
            v = self.fat(c)
            if v == 0xFFFFFFFF:
                return out
            c = v & 0x7FFFFFFF

    def allocate(self):
        for n in range(self.alloc_end):
            if self.fat(n) & 0x80000000 == 0:
                self.set_fat(n, 0xFFFFFFFF)
                return n
        raise SystemExit("card full")

    def read_chain(self, first):
        return b"".join(self.cluster(self.alloc_offset + c) for c in self.chain(first))

    def write_data(self, payload):
        """payload into new clusters; returns the first relative cluster."""
        n = max(1, -(-len(payload) // self.csize))
        cl = [self.allocate() for _ in range(n)]
        for a, b in zip(cl, cl[1:]):
            self.set_fat(a, 0x80000000 | b)
        payload = payload.ljust(n * self.csize, b"\0")
        for k, c in enumerate(cl):
            self.write_cluster(self.alloc_offset + c, payload[k * self.csize:(k + 1) * self.csize])
        return cl[0]

    def entries(self, first, count):
        data = self.read_chain(first)
        return [data[k * 512:(k + 1) * 512] for k in range(count)]

    def set_entry(self, first, index, entry):
        chain = self.chain(first)
        per = self.csize // 512
        while index // per >= len(chain):
            new = self.allocate()
            self.set_fat(chain[-1], 0x80000000 | new)
            chain.append(new)
            self.write_cluster(self.alloc_offset + new, b"\0" * self.csize)
        c = chain[index // per]
        data = bytearray(self.cluster(self.alloc_offset + c))
        data[(index % per) * 512:(index % per + 1) * 512] = entry
        self.write_cluster(self.alloc_offset + c, bytes(data))


STAMP_TIME = None  # the entries' time (seconds since 1970, local); None: now


def tod():
    # the PS2's clock is JST; the port's memory card dates are the local time + 9 hours (shino_main.cpp)
    base = STAMP_TIME if STAMP_TIME is not None else time.time()
    t = time.gmtime(base - time.timezone + (3600 if time.localtime(base).tm_isdst > 0 else 0) + 9 * 3600)
    return struct.pack("<BBBBBBH", 0, t.tm_sec, t.tm_min, t.tm_hour, t.tm_mday, t.tm_mon, t.tm_year)


def entry(mode, length, cluster, dir_entry, name):
    e = bytearray(512)
    stamp = tod()
    struct.pack_into("<HHI", e, 0, mode, 0, length)
    e[8:16] = stamp
    struct.pack_into("<II", e, 16, cluster, dir_entry)
    e[24:32] = stamp
    e[0x40:0x40 + len(name)] = name.encode()
    return bytes(e)


def main():
    cmd, path = sys.argv[1], sys.argv[2]
    card = Card(path)
    if cmd == "check":
        bad = total = 0
        for n in range(len(card.raw) // RAW):
            spare = bytes(card.raw[n * RAW + PAGE:n * RAW + PAGE + 12])
            if spare == b"\xff" * 12 or spare == b"\0" * 12:
                continue
            total += 1
            bad += page_ecc(card.page(n))[:12] != spare
        print(f"{total} pages with ECC, {bad} differ; superblock: cluster {card.csize} bytes, alloc_offset {card.alloc_offset}, "
              f"alloc_end {card.alloc_end}, root {card.root_cluster}, ifc {card.ifc[0]}")
        return
    root = struct.unpack_from("<I", card.entries(card.root_cluster, 1)[0], 4)[0]
    if cmd == "extract":  # extract <card.ps2> <name> <out dir>: a save directory's files, with its entries' raw dumps
        name, outdir = sys.argv[3], sys.argv[4]
        os.makedirs(outdir, exist_ok=True)
        for e in card.entries(card.root_cluster, root):
            if e[0x40:0x40 + 32].rstrip(bytes(1)).decode(errors="replace") != name:
                continue
            open(os.path.join(outdir, "_entry.bin"), "wb").write(e)
            first, count = struct.unpack_from("<I", e, 16)[0], struct.unpack_from("<I", e, 4)[0]
            for k, s in enumerate(card.entries(first, count)):
                mode, _, length = struct.unpack_from("<HHI", s, 0)
                fname = s[0x40:0x40 + 32].rstrip(bytes(1)).decode(errors="replace")
                open(os.path.join(outdir, f"_entry_{k}.bin"), "wb").write(s)
                print(f"{mode:04x} len {length} {fname}")
                if mode & 0x10:
                    data = card.read_chain(struct.unpack_from("<I", s, 16)[0])[:length]
                    open(os.path.join(outdir, fname), "wb").write(data)
            return
        raise SystemExit("no " + name)
    if cmd == "list":
        for e in card.entries(card.root_cluster, root):
            mode, _, length, = struct.unpack_from("<HHI", e, 0)
            print(f"{mode:04x} len {length} cluster {struct.unpack_from('<I', e, 16)[0]} {e[0x40:0x60].rstrip(bytes(1)).decode()}")
        return
    out, host = sys.argv[3], sys.argv[4]
    global STAMP_TIME
    STAMP_TIME = os.path.getmtime(host)  # the save directory's time, as the port wrote it
    name = os.path.basename(os.path.normpath(host))
    files = sorted(f for f in os.listdir(host) if os.path.isfile(os.path.join(host, f)))
    # The save directory: ".", "..", then its files.
    dir_first = card.write_data(b"\0" * card.csize)
    subs = [entry(0x8427, 0, 0, root, "."), entry(0x8427, 0, 0, 0, "..")]  # as MCMAN writes them (a real save's)
    for f in files:
        data = open(os.path.join(host, f), "rb").read()
        first = card.write_data(data)
        subs.append(entry(0x8497, len(data), first, 0, f))
    for k, e in enumerate(subs):
        card.set_entry(dir_first, k, e)
    # Into the root: its next entry, and the root's "." length.
    card.set_entry(card.root_cluster, root, entry(0x8427, len(subs), dir_first, 0, name))
    dot = bytearray(card.entries(card.root_cluster, 1)[0])
    struct.pack_into("<I", dot, 4, root + 1)
    card.set_entry(card.root_cluster, 0, bytes(dot))
    open(out, "wb").write(card.raw)
    print(f"{name}: {len(files)} files, directory at cluster {dir_first}; root now {root + 1} entries")


main()
