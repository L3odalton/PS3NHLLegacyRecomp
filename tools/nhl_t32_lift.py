"""[NHL local patch #329] Lift the 1.01 EBOOT with Puck Peak's 32-team patch in it.

    python -I tools/nhl_t32_lift.py <patch.json> <out dir> [--baseline]

<patch.json> is the 32-team entry as {"writes": [[addr, game word, new word], ...],
"caves": [[hook addr, game word, [words]], ...]} (made by nhl_t32_patch.py from Puck Peak's
RPCS3 patch text). Code words (below --code-end) go into a copy of the ELF; data words are
written at boot instead (nhl_t32.cpp). Each cave (RPCS3 `calloc`: the hooked instruction jumps
to the words, which then fall back to the next instruction) is lifted inline in place of the
hooked instruction, so the patched function stays one C function. The lift uses the port's
lifter and options unchanged (BUILDING.md), so a baseline run (--baseline: no patch) gives the
same text as the port's own lift and the two can be compared function by function.

The inline-cave idea follows Puck Peak's tools/native_patch/lift.py (MIT,
github.com/MatusRiedl/nhl-legacy-pc-online-blueline).
"""
import json
import os
import struct
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
WORK = os.path.normpath(os.path.join(HERE, '..'))
CODE_END = 0x1A62E4C
ENV = 'NHL_T32_LIFT'   # spawned lifter workers import this file again: pass the arguments on
if ENV in os.environ:
    PATCH, OUT, BASELINE = json.loads(os.environ[ENV])
else:
    PATCH, OUT = sys.argv[1], sys.argv[2]
    BASELINE = '--baseline' in sys.argv
    os.environ[ENV] = json.dumps([PATCH, OUT, BASELINE])

sys.path.insert(0, os.path.join(WORK, 'ps3recomp', 'ps3recomp-master', 'tools'))
import ppu_lifter as L                      # noqa: E402
from ppu_disasm import disassemble_bytes   # noqa: E402

_patch = json.load(open(PATCH))
CAVE_BASE = 0x0F000000                      # labels only: outside every guest code address
CAVES = {} if BASELINE else {h: (CAVE_BASE + i * 0x1000, ws) for i, (h, _old, ws) in enumerate(_patch['caves'])}
_translate = L.PPULifter._translate


def _branch_targets(ins):
    out = set()
    for i in ins:
        if i.mnemonic.startswith('b') and i.mnemonic not in ('blr', 'bctr', 'bctrl', 'bl', 'blrl') \
                and not i.mnemonic.startswith(('bclr', 'bcctr')):
            for op in L._parse_operands(i.operands):
                if op.startswith('0x'):
                    out.add(int(op, 16))
    return out


def _ctr_jumps(ws, base):
    """{cave addr of a bctr: guest target} for `lis r12,hi / ori r12,r12,lo / mtctr r12 / bctr` --
    a cave's way back into its own function at another spot (RPCS3 runs it from far memory)."""
    out, r12 = {}, None
    for k, w in enumerate(ws):
        op = w >> 26
        if op == 15 and (w >> 21 & 31) == 12 and (w >> 16 & 31) == 0:
            r12 = (w & 0xffff) << 16
        elif op == 24 and (w >> 21 & 31) == 12 and (w >> 16 & 31) == 12 and r12 is not None:
            r12 |= w & 0xffff
        elif op == 19 and (w >> 1 & 0x3ff) == 528 and not w & 1:
            assert (w >> 21 & 31) == 20 and r12 is not None, 'cave has a bctr from an unknown CTR: %x' % (base + 4 * k)
            out[base + 4 * k] = r12
        elif op == 19 and (w >> 1 & 0x3ff) == 528:
            pass                                    # bctrl: a call through the guest table, lifted as is
        elif (w >> 21 & 31) == 12 and op not in (31, 19):
            r12 = None                              # r12 overwritten by something else
    return out


_CAVE_JUMPS = {h: _ctr_jumps(ws, base) for h, (base, ws) in CAVES.items()}


def _translate_with_caves(self, insn, func):
    cave = CAVES.get(insn.addr)
    if cave is None or getattr(self, '_t32_in_cave', False):
        if getattr(self, '_t32_in_cave', False) and insn.addr in self._t32_jumps:
            return f'goto loc_{self._t32_jumps[insn.addr]:08X};   /* [NHL-T32] cave jumps back into the function */'
        return _translate(self, insn, func)
    base, ws = cave
    ins = disassemble_bytes(struct.pack('>%dI' % len(ws), *ws), base, True)
    end = base + 4 * len(ws)
    targets = _branch_targets(ins)
    jumps = _CAVE_JUMPS[insn.addr]
    assert all(base <= t <= end for t in targets), 'cave branches out: %x' % insn.addr
    assert not any(w >> 26 == 18 and w & 3 for w in ws), 'cave has a bl/ba (RPCS3 memory): %x' % insn.addr
    assert all(func.start_addr <= t < func.end_addr for t in jumps.values()), 'cave jumps out of its function: %x' % insn.addr
    fake = L.LiftedFunction(name=func.name, start_addr=base, end_addr=end + 4)
    keep = self.code_hi
    self.code_hi, self._t32_in_cave, self._t32_jumps = None, True, jumps   # cave addresses are not guest code
    try:
        func.body_lines.append(f'    /* [NHL-T32] Puck Peak 32-team code in place of 0x{insn.raw:08X} at 0x{insn.addr:08X} */')
        for i in ins:
            if i.addr in targets:
                func.body_lines.append(f'loc_{i.addr:08X}:')
            line = _translate_with_caves(self, i, fake)
            if line:
                func.body_lines.append(f'    {line}')
    finally:
        self.code_hi, self._t32_in_cave, self._t32_jumps = keep, False, {}
    return f'loc_{end:08X}: ;' if end in targets else ';'


_lift_function = L.PPULifter.lift_function


def _lift_function_with_labels(self, instructions, start, end):
    """The labels a cave jumps back to: the lifter emits loc_X only for targets it knows, and
    in-range jump-table cases are one such list (keyed here by the hook, which is no bctr)."""
    added = []
    for h, jumps in _CAVE_JUMPS.items():
        if jumps and start <= h < end and h not in self.jump_tables:
            self.jump_tables[h] = sorted(set(jumps.values()))
            added.append(h)
    try:
        return _lift_function(self, instructions, start, end)
    finally:
        for h in added:
            del self.jump_tables[h]


L.PPULifter._translate = _translate_with_caves
L.PPULifter.lift_function = _lift_function_with_labels


def patched_elf(src, dst):
    d = bytearray(open(src, 'rb').read())
    phoff = struct.unpack_from('>Q', d, 0x20)[0]
    phent, phnum = struct.unpack_from('>HH', d, 0x36)
    segs = []
    for k in range(phnum):
        t, _f, off, va, _pa, fsz, _m, _a = struct.unpack_from('>IIQQQQQQ', d, phoff + k * phent)
        if t == 1:
            segs.append((va, va + fsz, off))
    n = 0
    for a, old, new in ([] if BASELINE else _patch['writes']):
        if a >= CODE_END:
            continue
        va, _e, off = next(s for s in segs if s[0] <= a < s[1])
        assert struct.unpack_from('>I', d, a - va + off)[0] == old, 'not the game word at %x' % a
        struct.pack_into('>I', d, a - va + off, new)
        n += 1
    for h, old, _ws in ([] if BASELINE else _patch['caves']):
        va, _e, off = next(s for s in segs if s[0] <= h < s[1])
        assert struct.unpack_from('>I', d, h - va + off)[0] == old, 'not the game word at hook %x' % h
    open(dst, 'wb').write(d)
    return n


if __name__ == '__main__':
    os.makedirs(OUT, exist_ok=True)
    elf = os.path.join(OUT, 'baseline.elf' if BASELINE else 'patched.elf')
    print('code words written', patched_elf(os.path.join(WORK, 'bin', 'EBOOT_v101.elf'), elf), 'caves', len(CAVES), flush=True)
    n = os.path.join(WORK, 'nhl', 'out', 'EBOOT_v101')
    sys.argv = ['ppu_lifter.py', elf, '--functions', n + '.functions.json', '--hle-stubs', n + '.imports.json',
                '--code-end', hex(CODE_END), '--chunks', '256', '--output', os.path.join(OUT, 'recompiled')]
    L.main()
