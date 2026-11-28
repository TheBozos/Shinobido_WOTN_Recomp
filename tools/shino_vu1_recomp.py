"""shino_vu1_recomp.py <SCES_539.31> <out dir> [--files N]: the game's VU1 microprograms recompiled to C++.

The game keeps its VU1 code in its executable as DMA packets of VIF codes (a tag, then MPG codes and their 64-bit
instruction pairs) and sends one to VIF1 before the programs that use it. Every such packet is found by its shape
(a tag whose data are only NOP and MPG codes, ending where the tag's quadwords end) and compiled: an "image", the code
the packet loads, becomes one C++ function that runs a program from any of its entries (runtime/shino_vu.h).

The compiled code does what runtime/shino_vu1.cpp's interpreter does, pair by pair, with the same operations
(runtime/shino_vu.h): the upper instruction computed from the registers before the lower one, committed after it; the
branches' delay slot; the E bit ending the program after the next pair; Q landing 7 pairs after DIV / SQRT (13 after
RSQRT) or at WAITQ; FMAND / FMEQ / FMOR reading the MAC flags of 4 pairs earlier. What no instruction can observe is
left out: Q's countdown where no result can be pending, the MAC flags' history where nothing reads it within 4 pairs,
the MAC flags themselves where the next result replaces them unread. The rarer instructions run through the
interpreter's own functions. A pair the compiled code cannot follow (a branch in a delay slot, an E bit on a branch)
hands the program to the interpreter there.

Writes <out dir>/shino_vu1_table.cpp and shino_vu1_NN.cpp (N files, 8 by default). Nothing from the disc is kept in the
repository: the output goes to the build.
"""
import os
import re
import struct
import sys

MASK = 0x3FF8  # VU1's code memory, bytes
PAIRS = 2048
SEGMENT = 64   # pairs: runtime/shino_vu.h's kSegmentPairs


# ---- The packets ------------------------------------------------------------------------------------------------------

def load_segments(elf):
    phoff = struct.unpack_from('<I', elf, 0x1C)[0]
    phnum = struct.unpack_from('<H', elf, 0x2C)[0]
    out = []
    for i in range(phnum):
        kind, off, va, _, size, _, _, _ = struct.unpack_from('<8I', elf, phoff + i * 32)
        if kind == 1 and size:
            out.append((va, elf[off:off + size]))
    return out


def packets(elf):
    """(EE address, [(micro pair address, pairs, bytes)]) for every microcode packet."""
    for va, data in load_segments(elf):
        for o in range(0, len(data) - 16, 16):
            t0, t1, c0, c1 = struct.unpack_from('<4I', data, o)
            qwc = t0 & 0xFFFF
            if qwc == 0 or (t0 >> 16) & 0xFFF or t1 != 0:
                continue
            if (c0 >> 24) & 0x7F != 0x4A and (c1 >> 24) & 0x7F != 0x4A:
                continue
            stream = data[o + 8:o + 16 + qwc * 16]
            if len(stream) != 8 + qwc * 16:
                continue
            at, loads, ok = 0, [], True
            while at + 4 <= len(stream):
                code = struct.unpack_from('<I', stream, at)[0]
                at += 4
                cmd = (code >> 24) & 0x7F
                if cmd == 0:
                    continue
                if cmd == 0x4A and at % 8 == 0:
                    num = (code >> 16) & 0xFF or 256
                    loads.append((code & 0xFFFF, num, stream[at:at + num * 8]))
                    at += num * 8
                    continue
                ok = False
                break
            if ok and loads and at == len(stream):
                yield va + o, loads


def images(elf):
    """The packets' code as contiguous runs of pairs: (EE address, first pair, [(lo, up)]), duplicates once."""
    seen, result = set(), []
    for address, loads in packets(elf):
        pairs = {}
        for base, num, data in loads:
            for k in range(num):
                pairs[(base + k) & (PAIRS - 1)] = struct.unpack_from('<2I', data, 8 * k)
        ordered = sorted(pairs)
        start = 0
        while start < len(ordered):
            end = start
            while end + 1 < len(ordered) and ordered[end + 1] == ordered[end] + 1:
                end += 1
            first = ordered[start]
            code = [pairs[p] for p in ordered[start:end + 1]]
            key = (first, tuple(code))
            if key not in seen:
                seen.add(key)
                result.append((address, first, code))
            start = end + 1
    return result


# ---- Decoding (runtime/shino_vu1.cpp's decodePair and decodeLower) --------------------------------------------------

ARITH_TABLE = [
    (0, 1), (0, 1), (0, 1), (0, 1), (1, 1), (1, 1), (1, 1), (1, 1), (2, 1), (2, 1), (2, 1), (2, 1),
    (3, 1), (3, 1), (3, 1), (3, 1), (5, 1), (5, 1), (5, 1), (5, 1), (6, 1), (6, 1), (6, 1), (6, 1),
    (4, 1), (4, 1), (4, 1), (4, 1), (4, 2), (5, 3), (4, 3), (6, 3), (0, 2), (2, 2), (0, 3), (2, 3),
    (1, 2), (3, 2), (1, 3), (3, 3), (0, 0), (2, 0), (4, 0), (5, 0), (1, 0), (3, 0), (-1, 0), (6, 0)]
ACCQ = [(0, 2), (2, 2), (0, 3), (2, 3), (1, 2), (3, 2), (1, 3), (3, 3)]
BRANCHES = {'B', 'BAL', 'JR', 'JALR', 'IBEQ', 'IBNE', 'IBLTZ', 'IBGTZ', 'IBLEZ', 'IBGEZ'}


class Pair:
    def __init__(self, lo, up, pair):
        self.lo, self.up, self.pair = lo, up, pair
        pc = pair * 8
        self.pc = pc
        self.loi = bool((up >> 31) & 1)
        self.end = bool((up >> 30) & 1)
        # upper
        self.dest, self.ft, self.fs, self.fd, self.bc = (up >> 21) & 15, (up >> 16) & 31, (up >> 11) & 31, (up >> 6) & 31, up & 3
        self.kind, self.fn, self.operand, self.to_acc = 'scalar', 0, 0, False
        op = up & 0x3F
        if op < 0x3C:
            if op < 0x30 and ARITH_TABLE[op][0] >= 0:
                self.arith(*ARITH_TABLE[op], False)
            elif op == 0x2E:
                self.kind = 'opmsub'
        else:
            sp = ((up >> 6) & 0x1F) << 2 | (up & 3)
            if sp <= 0x0F:
                self.arith(sp >> 2, 1, True)
            elif 0x18 <= sp <= 0x1B:
                self.arith(4, 1, True)
            elif sp == 0x1C:
                self.arith(4, 2, True)
            elif sp == 0x1E:
                self.arith(4, 3, True)
            elif 0x20 <= sp <= 0x27:
                self.arith(*ACCQ[sp - 0x20], True)
            elif sp == 0x28:
                self.arith(0, 0, True)
            elif sp == 0x29:
                self.arith(2, 0, True)
            elif sp == 0x2A:
                self.arith(4, 0, True)
            elif sp == 0x2C:
                self.arith(1, 0, True)
            elif sp == 0x2D:
                self.arith(3, 0, True)
            elif sp == 0x2F:
                self.kind = 'nop'
            elif 0x10 <= sp <= 0x13:
                self.kind, self.fn = 'itof', sp - 0x10
            elif 0x14 <= sp <= 0x17:
                self.kind, self.fn = 'ftoi', sp - 0x14
            elif sp == 0x1D:
                self.kind = 'abs'
            elif sp == 0x1F:
                self.kind = 'clip'
            elif sp == 0x2E:
                self.kind = 'opmula'
        self.sets_mac = self.kind == 'arith' and self.fn <= 4
        # Whether the upper instruction writes the MAC flags: the arithmetic but on vf0; OPMSUB, OPMULA (upper()).
        if self.kind == 'arith':
            self.writes_mac = self.sets_mac and (self.to_acc or self.fd != 0)
        elif self.kind == 'opmula':
            self.writes_mac = True
        elif self.kind == 'opmsub':
            self.writes_mac = self.fd != 0
        else:
            self.writes_mac = False
        # XTOP / XITOP (decoded from the lower word whatever the I bit says, as decodePair does)
        self.xtop, self.xreg = 0, 0
        if (lo >> 31) and (lo & 0x3F) >= 0x3C:
            lsp = ((lo >> 6) & 0x1F) << 2 | (lo & 3)
            if lsp in (0x68, 0x69):
                self.xtop, self.xreg = (1 if lsp == 0x68 else 2), (lo >> 16) & 15
        # lower
        self.is_, self.it, self.id = (lo >> 11) & 31, (lo >> 16) & 31, (lo >> 6) & 31
        self.ldest, self.fsf, self.ftf = (lo >> 21) & 15, (lo >> 21) & 3, (lo >> 23) & 3
        imm11 = ((lo & 0x7FF) ^ 0x400) - 0x400
        self.imm = 0
        self.target = (pc + 8 + imm11 * 8) & MASK
        self.lk = self.decode_lower(lo, imm11)

    def arith(self, fn, operand, to_acc):
        self.kind, self.fn, self.operand, self.to_acc = 'arith', fn, operand, to_acc

    def decode_lower(self, lo, imm11):
        if self.loi:
            return 'NONE'
        if lo >> 31:
            op = lo & 0x3F
            simple = {0x30: 'IADD', 0x31: 'ISUB', 0x34: 'IAND', 0x35: 'IOR'}
            if op in simple:
                return simple[op]
            if op == 0x32:
                self.imm = (((lo >> 6) & 31) ^ 16) - 16
                return 'IADDI'
            if op < 0x3C:
                return 'SLOW'
            sp = ((lo >> 6) & 0x1F) << 2 | (lo & 3)
            return {0x30: 'MOVE', 0x31: 'MR32', 0x34: 'LQI', 0x35: 'SQI', 0x36: 'LQD', 0x37: 'SQD', 0x38: 'DIV',
                    0x39: 'SQRT', 0x3A: 'RSQRT', 0x3B: 'WAITQ', 0x3C: 'MTIR', 0x3D: 'MFIR', 0x3E: 'ILWR', 0x3F: 'ISWR',
                    0x68: 'NONE', 0x69: 'NONE', 0x6C: 'XGKICK'}.get(sp, 'SLOW')
        op = lo >> 25
        if op in (0x00, 0x01, 0x04, 0x05):
            self.imm = imm11
            return {0x00: 'LQ', 0x01: 'SQ', 0x04: 'ILW', 0x05: 'ISW'}[op]
        if op in (0x08, 0x09):
            self.imm = ((lo >> 10) & 0x7800) | (lo & 0x7FF)
            return 'IADDIU' if op == 0x08 else 'ISUBIU'
        if op in (0x10, 0x11, 0x12, 0x13):
            self.imm = lo & 0xFFFFFF
            return {0x10: 'FCEQ', 0x11: 'FCSET', 0x12: 'FCAND', 0x13: 'FCOR'}[op]
        if op in (0x14, 0x15, 0x16, 0x17):
            self.imm = ((lo >> 10) & 0x800) | (lo & 0x7FF)
            return {0x14: 'FSEQ', 0x15: 'FSSET', 0x16: 'FSAND', 0x17: 'FSOR'}[op]
        return {0x18: 'FMEQ', 0x1A: 'FMAND', 0x1B: 'FMOR', 0x1C: 'FCGET', 0x20: 'B', 0x21: 'BAL', 0x24: 'JR',
                0x25: 'JALR', 0x28: 'IBEQ', 0x29: 'IBNE', 0x2C: 'IBLTZ', 0x2D: 'IBGTZ', 0x2E: 'IBLEZ',
                0x2F: 'IBGEZ'}.get(op, 'SLOW')

    @property
    def branch(self):
        return self.lk in BRANCHES

    @property
    def reads_history(self):  # FMEQ, FMAND, FMOR
        return not self.loi and not (self.lo >> 31) and (self.lo >> 25) in (0x18, 0x1A, 0x1B)

    @property
    def reads_status(self):  # FSEQ, FSSET, FSAND, FSOR
        return not self.loi and not (self.lo >> 31) and 0x14 <= (self.lo >> 25) <= 0x17


# ---- One image ----------------------------------------------------------------------------------------------------------

EXIT = ('exit',)


class Image:
    def __init__(self, ident, address, first, code):
        self.id, self.address, self.first = ident, address, first
        self.pairs = {first + k: Pair(lo, up, first + k) for k, (lo, up) in enumerate(code)}
        self.last = first + len(code) - 1
        self.code = code

    def has(self, p):
        return self.first <= p <= self.last

    def bail(self, p):
        """A pair the compiled code hands to the interpreter (before running it)."""
        x = self.pairs[p]
        if not (x.branch or x.end):
            return False
        if x.branch and x.end:
            return True
        s = p + 1
        if not self.has(s):
            return True
        slot = self.pairs[s]
        return slot.branch or slot.end

    def next_pair(self, p):
        return p + 1 if self.has(p + 1) and (p + 1) * 8 <= MASK else None

    # Nodes: ('s', p) the pair p entered on its own; ('c', p) the pair p as the delay slot of p - 1 (or after its E bit).
    def successors(self, node):
        kind, p = node
        x = self.pairs[p]
        if kind == 's':
            if self.bail(p):
                return []
            if x.branch or x.end:
                return [('c', p + 1)]
            n = self.next_pair(p)
            return [('s', n)] if n is not None else [EXIT]
        b = self.pairs[p - 1]
        if b.end:
            return [EXIT]
        out = []
        if b.lk in ('JR', 'JALR'):
            return [EXIT]
        t = b.target // 8
        out.append(('s', t) if self.has(t) else EXIT)
        if b.lk not in ('B', 'BAL'):
            n = self.next_pair(p)
            out.append(('s', n) if n is not None else EXIT)
        return out

    def analyse(self, entry=None):
        # Every pair can be entered (a program's start, a JR's target, where the interpreter hands a program back),
        # with what the code there assumes checked at the entry: Q's countdown no longer than the code counts down.
        # With `entry`: that pair alone (a VU0 program's own function, emit_image).
        entries = [('s', entry)] if entry is not None else [('s', p) for p in self.pairs]
        reach, todo = set(), list(entries)
        while todo:
            n = todo.pop()
            if n == EXIT or n in reach:
                continue
            reach.add(n)
            todo.extend(self.successors(n))
        self.reach = reach
        self.entry_set = set(p for _, p in entries)
        bails = {n for n in reach if n[0] == 's' and self.bail(n[1])}
        # Q: the largest countdown possible at each node's start (forward) from the DIV / SQRT / RSQRT before it; an
        # entry with a longer one pending goes to the interpreter (the dispatch's check).
        q = {n: 0 for n in reach}
        work = list(reach)
        while work:
            n = work.pop()
            if n in bails:
                continue
            x = self.pairs[n[1]]
            out = max(q[n] - 1, 0)
            if x.lk in ('DIV', 'SQRT'):
                out = 7
            elif x.lk == 'RSQRT':
                out = 13
            elif x.lk == 'WAITQ':
                out = 0
            for s in self.successors(n):
                if s != EXIT and out > q[s]:
                    q[s] = out
                    work.append(s)
        self.q = q
        # MAC history: the distance to the next reader (or exit) along any path (backward)
        INF = 99
        dist = {n: INF for n in reach}
        changed = True
        while changed:
            changed = False
            for n in reach:
                if n in bails:
                    continue
                d = INF
                for s in self.successors(n):
                    if s == EXIT or s in bails:
                        d = min(d, 1)
                    else:
                        d = min(d, 1 if self.pairs[s[1]].reads_history else 1 + dist[s])
                if d < dist[n]:
                    dist[n] = d
                    changed = True
        self.push = {n: dist[n] <= 4 for n in reach}
        # MAC flags: whether a result's flags are read (by a push, a status read, the end) before the next result
        live_in = {n: False for n in reach}
        changed = True
        while changed:
            changed = False
            for n in reach:
                if n in bails:
                    new = True
                else:
                    x = self.pairs[n[1]]
                    out = self.live_out(n, live_in, bails)
                    new = x.reads_status or (not x.writes_mac and (self.push[n] or out))
                if new != live_in[n]:
                    live_in[n] = new
                    changed = True
        self.live_in = live_in
        self.bails = bails

    def live_out(self, n, live_in, bails):
        for s in self.successors(n):
            if s == EXIT or s in bails or live_in[s]:
                return True
        return False

    def flags(self, n):
        x = self.pairs[n[1]]
        return x.writes_mac and (self.push[n] or self.live_out(n, self.live_in, self.bails))


# ---- C++ ------------------------------------------------------------------------------------------------------------------

def F(r):
    """vf r as the compiled code holds it: a local (vf0 the constant)."""
    return 'vf0()' if r == 0 else f'f{r}'


def I(r):
    """vi r: a local (vi0 always 0: it is never written)."""
    return '0u' if r & 15 == 0 else f'i{r & 15}'


def set_vf(r, dest, value):
    """vf r's dest lanes from value (vf0: dropped)."""
    return '' if r == 0 else f'f{r} = blend({dest}, {value}, f{r});'


def set_vi(r, value):
    """vi r = value, 16 bits (vi0: dropped)."""
    return '' if r & 15 == 0 else f'i{r & 15} = ({value}) & 0xFFFFu;'


def emit_pair(img, node, out):
    """One pair's code (in braces); a branch's lower instruction sets `take` / `to` of the enclosing block. The VU
    registers are the function's locals (f1-f31, fa ACC, i1-i15); what goes to the interpreter's functions is stored
    to the unit first and loaded back after (SHINO_STORE / SHINO_LOAD)."""
    p = node[1]
    x = img.pairs[p]
    w = out.append
    w('    {')
    w('        ++n;')
    if img.q[node] > 0:
        w('        if (qd && --qd == 0) qv = qp;')
        if x.lk in ('DIV', 'SQRT', 'RSQRT'):  # the divider busy: the pair waits for its result (Q written), then issues
            w('        if (qd) { qv = qp; qd = 0; }')
    if x.kind == 'arith':
        b = {0: F(x.ft), 1: f'bcast({F(x.ft)}, {x.bc})', 2: '_mm_set1_ps(qv)', 3: '_mm_set1_ps(iv)'}[x.operand]
        w(f'        const __m128 u = arithV({x.fn}, {F(x.fs)}, {b}, fa);')
    elif x.kind in ('itof', 'ftoi'):
        w(f'        const __m128 u = fromVec({x.kind}V(toVec({F(x.fs)}), {x.fn}));')
    elif x.kind == 'abs':
        w(f'        const __m128 u = fromVec(absV(toVec({F(x.fs)})));')
    elif x.kind == 'clip':
        w(f'        const uint32_t u = clipV(v.clip, toVec({F(x.fs)}), toVec({F(x.ft)}));')
    elif x.kind == 'opmula':
        w(f'        const __m128 u = opmulaV({F(x.fs)}, {F(x.ft)}, fa);')
    elif x.kind == 'opmsub':
        w(f'        const __m128 u = opmsubV({F(x.fs)}, {F(x.ft)}, fa, {F(x.fd)});')
    elif x.kind == 'scalar':
        w('        SHINO_STORE;')
        w('        UpperResult u;')
        w(f'        upperSlow(0x{x.up:08x}u, u);')
    if x.xtop and x.xreg:
        w(f'        i{x.xreg} = {"top" if x.xtop == 1 else "itop"}() & 0xFFFFu;')
    lk, s_, t_, d_ = x.lk, x.is_, x.it, x.id
    imm = f'{x.imm & 0xFFFFFFFF}u'
    first = next((f for f in range(4) if (x.ldest >> (3 - f)) & 1), None)  # ILW's field
    L = {
        'NONE': '',
        'IADD': set_vi(d_, f'{I(s_)} + {I(t_)}'),
        'ISUB': set_vi(d_, f'{I(s_)} - {I(t_)}'),
        'IADDI': set_vi(t_, f'{I(s_)} + {imm}'),
        'IAND': set_vi(d_, f'{I(s_)} & {I(t_)}'),
        'IOR': set_vi(d_, f'{I(s_)} | {I(t_)}'),
        'IADDIU': set_vi(t_, f'{I(s_)} + {x.imm}u'),
        'ISUBIU': set_vi(t_, f'{I(s_)} - {x.imm}u'),
        'MOVE': set_vf(t_, x.ldest, F(s_)),
        'MR32': set_vf(t_, x.ldest, f'mr32V({F(s_)})'),
        'LQI': f'{set_vf(t_, x.ldest, f"load1(v, {I(s_)})")} {set_vi(s_, f"{I(s_)} + 1")}',
        'SQI': f'store1V(v, {I(t_)}, {F(s_)}, {x.ldest}); {set_vi(t_, f"{I(t_)} + 1")}',
        'LQD': f'{set_vi(s_, f"{I(s_)} - 1")} {set_vf(t_, x.ldest, f"load1(v, {I(s_)})")}',
        'SQD': f'{set_vi(t_, f"{I(t_)} - 1")} store1V(v, {I(t_)}, {F(s_)}, {x.ldest});',
        'LQ': set_vf(t_, x.ldest, f'load1(v, {I(s_)} + {imm})'),
        'SQ': f'store1V(v, {I(t_)} + {imm}, {F(s_)}, {x.ldest});',
        'ILW': set_vi(t_, f'word1(v, {I(s_)} + {imm}, {first})') if first is not None else '',
        'ILWR': set_vi(t_, f'word1(v, {I(s_)}, {first})') if first is not None else '',
        'ISW': ' '.join(f'setWord1(v, {I(s_)} + {imm}, {f}, {I(t_)});' for f in range(4) if (x.ldest >> (3 - f)) & 1),
        'ISWR': ' '.join(f'setWord1(v, {I(s_)}, {f}, {I(t_)});' for f in range(4) if (x.ldest >> (3 - f)) & 1),
        'MTIR': set_vi(t_, f'asU(lane({F(s_)}, {x.fsf}))'),
        'MFIR': set_vf(t_, x.ldest, f'mfirV({I(s_)})'),
        'DIV': f'qp = divideResult(0, lane({F(s_)}, {x.fsf}), lane({F(t_)}, {x.ftf})); qd = 7;',
        'SQRT': f'qp = divideResult(1, lane({F(s_)}, {x.fsf}), lane({F(t_)}, {x.ftf})); qd = 7;',
        'RSQRT': f'qp = divideResult(2, lane({F(s_)}, {x.fsf}), lane({F(t_)}, {x.ftf})); qd = 13;',
        'WAITQ': 'if (qd) { qv = qp; qd = 0; }',
        'FMEQ': set_vi(t_, f'{I(s_)} == v.macHistory[v.macAt & 3u]'),
        'FMAND': set_vi(t_, f'{I(s_)} & v.macHistory[v.macAt & 3u]'),
        'FMOR': set_vi(t_, f'{I(s_)} | v.macHistory[v.macAt & 3u]'),
        'FCEQ': f'i1 = (v.clip & 0xFFFFFFu) == {x.imm}u;',
        'FCSET': f'v.clip = {x.imm}u;',
        'FCAND': f'i1 = (v.clip & {x.imm}u) != 0;',
        'FCOR': f'i1 = ((v.clip | {x.imm}u) & 0xFFFFFFu) == 0xFFFFFFu;',
        'FCGET': set_vi(t_, 'v.clip & 0xFFFu'),
        'FSEQ': set_vi(t_, f'(v.status & 0xFFFu) == {x.imm}u'),
        'FSSET': f'v.status = (v.status & 0x3Fu) | {x.imm & 0xFC0}u;',
        'FSAND': set_vi(t_, f'v.status & {x.imm}u'),
        'FSOR': set_vi(t_, f'v.status | {x.imm}u'),
        'XGKICK': f'kick({I(s_)}, 0x{x.pc:04x}u);',
        'SLOW': f'SHINO_STORE; lowerSlow(0x{x.lo:08x}u, 0x{x.pc:04x}u); SHINO_LOAD;',
        'B': 'take = true;',
        'BAL': f'{set_vi(t_, f"{(x.pc + 16) // 8}u")} take = true;',
        'JR': f'to = {I(s_)} * 8u;',
        'JALR': f'to = {I(s_)} * 8u; {set_vi(t_, f"{(x.pc + 16) // 8}u")}',
        'IBEQ': f'take = {I(s_)} == {I(t_)};',
        'IBNE': f'take = {I(s_)} != {I(t_)};',
        'IBLTZ': f'take = s16({I(s_)}) < 0;',
        'IBGTZ': f'take = s16({I(s_)}) > 0;',
        'IBLEZ': f'take = s16({I(s_)}) <= 0;',
        'IBGEZ': f'take = s16({I(s_)}) >= 0;',
    }[lk]
    if L.strip():
        w('        ' + L.strip())
    flags = 'true' if img.flags(node) else 'false'
    if x.kind == 'arith':
        if x.to_acc:
            w(f'        fa = blend({x.dest}, u, fa);')
            if flags == 'true':
                w(f'        setFlags(v, {x.dest}, u);')
        elif x.fd != 0: # vf0: no write, no flags
            w(f'        f{x.fd} = blend({x.dest}, u, f{x.fd});')
            if flags == 'true':
                w(f'        setFlags(v, {x.dest}, u);')
    elif x.kind in ('itof', 'ftoi', 'abs'):
        if set_vf(x.ft, x.dest, 'u'):
            w('        ' + set_vf(x.ft, x.dest, 'u'))
    elif x.kind == 'clip':
        w('        v.clip = u;')
    elif x.kind == 'opmula': # ACC's xyz (upper() writes OPMULA's result with dest xyz)
        w('        fa = blend(14, u, fa);')
        if flags == 'true':
            w('        setFlags(v, 14, u);')
    elif x.kind == 'opmsub':
        if x.fd != 0:
            w(f'        f{x.fd} = blend({x.dest}, u, f{x.fd});')
            if flags == 'true':
                w(f'        setFlags(v, {x.dest}, u);')
    elif x.kind == 'scalar':
        w('        SHINO_STORE;')
        w('        commitSlow(u);')
        w('        SHINO_LOAD;')
    if img.push[node]:
        w('        macPush(v);')
    if x.loi:
        w(f'        iv = asF(0x{x.lo:08x}u);')
    w('    }')


def segment_check(img, p, ret):
    return f'    if (!segmentOk({img.id}, {p // SEGMENT})) return {ret};'


# The registers' locals a function's code names, and the ones it assigns
VF_NAME = re.compile(r'\b(f(?:[1-9]|[12][0-9]|3[01])|fa)\b')
VI_NAME = re.compile(r'\bi([1-9]|1[0-5])\b')
ASSIGNED = re.compile(r'\b(f(?:[1-9]|[12][0-9]|3[01])|fa|i(?:[1-9]|1[0-5])) = ')


def registers_code(body):
    """SHINO_LOAD / SHINO_STORE for the registers `body` names (the others stay in the unit, untouched), and the store
    on the way out for the ones it assigns: a short program no longer moves the 32 vectors and 15 integers each run."""
    text = '\n'.join(body)
    vf = sorted(set(VF_NAME.findall(text)), key=lambda r: (r == 'fa', int(r[1:]) if r != 'fa' else 0))
    vi = sorted(set(int(r) for r in VI_NAME.findall(text)))
    assigned = set(ASSIGNED.findall(text))

    def src(r):
        return 'v.acc.f' if r == 'fa' else f'v.vf[{r[1:]}].f'
    load = [f'{r} = _mm_loadu_ps({src(r)});' for r in vf] + [f'i{r} = static_cast<uint16_t>(v.vi[{r}]);' for r in vi]
    load += ['qd = v.qDelay; qv = v.q; qp = v.pendingQ; iv = v.i;']

    def store(only):
        out = [f'_mm_storeu_ps({src(r)}, {r});' for r in vf if not only or r in assigned]
        out += [f'v.vi[{r}] = static_cast<uint16_t>(i{r});' for r in vi if not only or f'i{r}' in assigned]
        return out + ['v.qDelay = qd; v.q = qv; v.pendingQ = qp; v.i = iv;']
    decl = []
    if vf:
        decl.append('    __m128 ' + ', '.join(vf) + ';')
    if vi:
        decl.append('    uint32_t ' + ', '.join(f'i{r}' for r in vi) + ';')
    return decl, ' '.join(load), ' '.join(store(False)), ' '.join(store(True))


def emit_image(img, entry=None):
    """The image as one function running a program from any of its pairs; with `entry`, the code reachable from that
    pair alone (a VU0 program: tools/shino_vcallms.py's VCALLMS entries), its own function."""
    img.analyse(entry)
    out = []
    w = out.append
    name = f'shino_vu1_image_{img.id}' + (f'_at_{entry:03x}' if entry is not None else '')
    if entry is None:
        w(f'// From the packet at 0x{img.address:x}: pairs 0x{img.first:03x} to 0x{img.last:03x}.')
    else:
        w(f'// The packet at 0x{img.address:x}\'s program at pair 0x{entry:03x}.')
    if entry is None:
        w(f'uint32_t {name}(Unit &v, uint32_t pc)')
    else:
        w(f'template <class U> static uint32_t {name}_on(U &v, uint32_t pc)')
    w('{')
    w('    uint32_t guard = 0, n = 0, ret = 0; // n: the pairs run (v.pairs, on the way out)')
    w('@DECL')
    w('    int qd; // Q: its countdown, its value, the value pending; I')
    w('    float qv, qp, iv;')
    w('    SHINO_LOAD;')
    w('dispatch:')
    w('    switch (pc)')
    w('    {')
    for p in sorted(img.entry_set):
        node = ('s', p)
        if node in img.bails:
            continue
        if img.q[node] >= 13:
            w(f'    case 0x{p * 8:04x}u: goto L{p:03x};')
        else:
            w(f'    case 0x{p * 8:04x}u: if (qd > {img.q[node]}) return pc | kInterpret; goto L{p:03x};')
    w('    default: return pc | kInterpret;')
    w('    }')
    for p in range(img.first, img.last + 1):
        node = ('s', p)
        if node not in img.reach:
            continue
        x = img.pairs[p]
        w(f'L{p:03x}:')
        if p % SEGMENT == 0 and p != img.first:
            w(segment_check(img, p, f'0x{p * 8:04x}u'))
        if node in img.bails:
            w(f'    return 0x{p * 8:04x}u | kInterpret;')
            continue
        if not (x.branch or x.end):
            emit_pair(img, node, out)
            n = img.next_pair(p)
            if n is None:
                w(f'    return 0x{((p + 1) * 8) & MASK:04x}u;')
            elif ('s', n) not in img.reach:
                raise AssertionError(f'image {img.id}: pair {n:x} after {p:x} unreachable')
            continue
        s = p + 1
        if s // SEGMENT != p // SEGMENT:
            w(segment_check(img, s, f'0x{p * 8:04x}u | kInterpret'))
        w('    {')
        w('    bool take = false;')
        w('    uint32_t to = 0;')
        emit_pair(img, node, out)
        emit_pair(img, ('c', s), out)
        slot_pc = (p * 8 + 8) & MASK
        if x.end:
            w(f'    v.tpc = 0x{slot_pc + 8:04x}u;')
            w('    return kEnd;')
        elif x.lk in ('JR', 'JALR'):
            w(f'    pc = to & 0x{MASK:04x}u;')
            if entry is not None: # a program's own function: the image's goes on from there
                w('    return pc;')
            else:
                w('    if (v.stopPairs && v.stopPairs[pc >> 3]) return pc; // a native draw takes over there (runtime/shino_native3d.cpp)')
                w(f'    if (pc < 0x{img.first * 8:04x}u || pc > 0x{img.last * 8:04x}u || !segmentOk({img.id}, pc / {SEGMENT * 8})) return pc;')
                w('    goto dispatch;')
        else:
            t = x.target // 8
            if img.has(t):
                jump = f'goto L{t:03x};'
                if t // SEGMENT not in (p // SEGMENT, s // SEGMENT) and t % SEGMENT != 0:
                    jump = f'{{ if (!segmentOk({img.id}, {t // SEGMENT})) return 0x{t * 8:04x}u; goto L{t:03x}; }}'
                if t <= p:
                    jump = f'{{ if (++guard > (1u << 22)) return 0x{t * 8:04x}u | kInterpret; {jump} }}'
            else:
                jump = f'return 0x{t * 8:04x}u;'
            if x.lk in ('B', 'BAL'):
                w(f'    {jump}')
            else:
                w(f'    if (take) {jump}')
                n = img.next_pair(s)
                if n is None:
                    w(f'    return 0x{(slot_pc + 8) & MASK:04x}u;')
                else:
                    w(f'    goto L{n:03x};')
        w('    }')
    w('out:')
    w('    SHINO_STORE_OUT;')
    w('    v.pairs += n;')
    w('    return ret;')
    w('}')
    decl, load, store, store_out = registers_code(out)
    final = []
    for line in out:
        if line == '@DECL':
            final.extend(decl)
            continue
        # every way out goes through `out`: the registers stored back to the unit, the pairs run counted (RET)
        if line.strip() != 'return ret;':
            line = re.sub(r'\breturn ([^;]+);', r'RET(\1);', line)
        line = line.replace('SHINO_STORE_OUT;', store_out).replace('SHINO_LOAD;', load).replace('SHINO_STORE;', store)
        final.append(line)
    if entry is not None:
        final.append(f'uint32_t {name}(Unit &v, uint32_t pc) {{ return {name}_on(v, pc); }}')
        if direct_ok(final):
            final.append(f'uint32_t {name}_direct(Vu0View &v, uint32_t pc) {{ return {name}_on(v, pc); }}')
    return final


def direct_ok(lines):
    """Whether a program's function can run on the EE's registers in place: nothing of the interpreter's (which works on
    the unit) in it."""
    text = '\n'.join(lines)
    return not any(k in text for k in ('upperSlow', 'lowerSlow', 'commitSlow', 'kick(', 'top()', 'stopPairs'))


# VU0's programs: every VCALLMS in the executable (tools/shino_vcallms.py; runtime/shino_render.cpp registers them), in
# pairs. Each gets a function of its own in the images of the VU0 microcode: the chains 0x1ec118 and 0x21c8a0 send
# (0x4f1500, 0x4f1a80) and the one the loader 0x231ec8 sends (0x4f2a70) (docs/RECOMP_NOTES.md, "VIF0").
VU0_ENTRIES = [0x000, 0x002, 0x009, 0x010, 0x017, 0x01e, 0x025, 0x027, 0x033, 0x03a, 0x07e, 0x096, 0x09d, 0x0a4, 0x181,
               0x18b, 0x1ba, 0x1be, 0x1cd]
VU0_PACKETS = {0x4f1500, 0x4f1a80, 0x4f2a70}


def vu0_entries(img):
    if img.address not in VU0_PACKETS:
        return []
    whole = Image(img.id, img.address, img.first, img.code)
    whole.analyse()
    return [e for e in VU0_ENTRIES if img.has(e) and ('s', e) not in whole.bails]


def main():
    args = sys.argv[1:]
    files = 8
    if '--files' in args:
        i = args.index('--files')
        files = int(args[i + 1])
        del args[i:i + 2]
    elf_path, out_dir = args
    elf = open(elf_path, 'rb').read()
    os.makedirs(out_dir, exist_ok=True)
    found = images(elf)
    imgs = [Image(i, address, first, code) for i, (address, first, code) in enumerate(found)]
    # spread the images over the files by size
    buckets = [[] for _ in range(files)]
    sizes = [0] * files
    for img in sorted(imgs, key=lambda m: -len(m.code)):
        k = sizes.index(min(sizes))
        buckets[k].append(img)
        sizes[k] += len(img.code)
    head = ['// Generated by tools/shino_vu1_recomp.py from the player\'s SCES_539.31: do not edit, do not commit.',
            '#include "shino_vu.h"', '',
            '// The VU registers in the function\'s locals (those its code names): loaded from the unit on the way in,',
            '// stored back on the way out (those it assigns) and around the interpreter\'s functions.',
            '#define RET(x) do { ret = (x); goto out; } while (0)', '',
            'namespace shino::vu', '{']
    stats = {'pairs': 0, 'bails': 0}
    for k, bucket in enumerate(buckets):
        lines = list(head)
        for img in sorted(bucket, key=lambda m: m.id):
            words = ', '.join(f'0x{lo:08x}u, 0x{up:08x}u' for lo, up in img.code)
            lines.append(f'extern const uint32_t shino_vu1_code_{img.id}[] = {{{words}}};')
            lines.extend(emit_image(img))
            for e in vu0_entries(img):
                lines.extend(emit_image(Image(img.id, img.address, img.first, img.code), e))
            stats['pairs'] += len(img.code)
            stats['bails'] += len(img.bails)
        lines.append('} // namespace shino::vu')
        write(os.path.join(out_dir, f'shino_vu1_{k:02d}.cpp'), lines)
    table = list(head)
    for img in imgs:
        table.append(f'extern const uint32_t shino_vu1_code_{img.id}[];')
        table.append(f'uint32_t shino_vu1_image_{img.id}(Unit &v, uint32_t pc);')
    entries = [(img, e, direct_ok(emit_image(Image(img.id, img.address, img.first, img.code), e)))
               for img in imgs for e in vu0_entries(img)]
    for img, e, direct in entries:
        table.append(f'uint32_t shino_vu1_image_{img.id}_at_{e:03x}(Unit &v, uint32_t pc);')
        if direct:
            table.append(f'uint32_t shino_vu1_image_{img.id}_at_{e:03x}_direct(Vu0View &v, uint32_t pc);')
    table.append('const Entry kEntries[] = {')
    for img, e, direct in entries:
        d = f'shino_vu1_image_{img.id}_at_{e:03x}_direct' if direct else 'nullptr'
        table.append(f'    {{{img.id}u, 0x{e:03x}u, shino_vu1_image_{img.id}_at_{e:03x}, {d}}},')
    table.append('};')
    table.append(f'const uint32_t kEntryCount = {len(entries)};')
    table.append('const Image kImages[] = {')
    for img in imgs:
        table.append(f'    {{0x{img.first:03x}u, {len(img.code)}u, shino_vu1_code_{img.id}, shino_vu1_image_{img.id}, 0x{img.address:x}u}},')
    table.append('};')
    table.append(f'const uint32_t kImageCount = {len(imgs)};')
    table.append('} // namespace shino::vu')
    write(os.path.join(out_dir, 'shino_vu1_table.cpp'), table)
    print(f'shino_vu1_recomp: {len(imgs)} images, {stats["pairs"]} pairs, '
          f'{stats["bails"]} pairs left to the interpreter')


def write(path, lines):
    with open(path, 'w') as f:
        f.write('\n'.join(lines) + '\n')


if __name__ == '__main__':
    main()
