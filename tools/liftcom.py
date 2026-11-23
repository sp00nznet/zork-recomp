"""Lift Infocom's IBM PC interpreter (a .COM) to C with pcrecomp's lift16.

    python tools/liftcom.py [game/zork1/_zork1.com]   ->  work/dos/gen/*.c

A .COM is one 64 KB segment: CS=DS=ES=SS=PSP, image at PSP:0100. Functions
are found by walking from 0100 (calls, jumps, branches) plus the code
pointers stored in the interpreter's opcode tables (found by scanning for
words that land on instructions the walk already reached as call targets'
neighbours -- see code_pointers). PCRECOMP_HOME or ../pcrecomp-zork.
"""
import os
import struct
import sys

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
PCR = os.environ.get('PCRECOMP_HOME') or os.path.join(os.path.dirname(ROOT), 'pcrecomp-zork')
for sub in ('disasm', 'lift'):
    sys.path.insert(0, os.path.join(PCR, 'tools', sub))
import decode16                     # noqa: E402
decode16.WRAP_NEAR_TARGETS = True
from decode16 import Decoder, OpType  # noqa: E402
import lift16                       # noqa: E402
from lift16 import Lifter           # noqa: E402

NL = chr(10)
PSP_SEG = 0x0100                    # src/dos/dos.c agrees (generated g_psp_seg)
TERMINATORS = {'ret', 'retf', 'iret', 'hlt'}
JCC = {'jo', 'jno', 'jb', 'jae', 'je', 'jne', 'jbe', 'ja', 'js', 'jns', 'jp',
       'jnp', 'jl', 'jge', 'jle', 'jg', 'loop', 'loopz', 'loopnz', 'jcxz'}


class Image:
    def __init__(self, path):
        self.com = open(path, 'rb').read()
        self.seg = bytearray(0x10000)
        self.seg[0x100:0x100 + len(self.com)] = self.com
        self.end = 0x100 + len(self.com)
        self.dec = Decoder(bytes(self.seg), PSP_SEG * 16)

    def decode(self, ip):
        self.dec.pos = ip
        try:
            return self.dec.decode_one()
        except (IndexError, KeyError):
            return None

    def word(self, at):
        return struct.unpack_from('<H', self.seg, at)[0]


def walk(im, entries):
    """Closure of each entry over jumps/branches. Returns bodies, indirect sites."""
    entries = set(entries)
    work = sorted(entries)
    bodies, indirect = {}, []
    while work:
        e = work.pop()
        if e in bodies:
            continue
        fn, todo = {}, [e]
        while todo:
            ip = todo.pop()
            if ip in fn or not (0x100 <= ip < im.end):
                continue
            ins = im.decode(ip)
            if ins is None or ins.mnemonic == 'db':
                print(f'  bad decode at {ip:04X} (fn {e:04X})')
                continue
            fn[ip] = ins
            m, o = ins.mnemonic, ins.op1
            nxt = (ip + ins.length) & 0xFFFF
            if m in TERMINATORS:
                continue
            if m == 'jmp':
                if o.type in (OpType.REL8, OpType.REL16):
                    todo.append(o.disp & 0xFFFF)
                else:
                    indirect.append((e, ins))
                continue
            if m in JCC:
                todo.append(o.disp & 0xFFFF)
            elif m == 'call':
                if o.type == OpType.REL16:
                    t = o.disp & 0xFFFF
                    if t not in entries:
                        entries.add(t)
                        work.append(t)
                else:
                    indirect.append((e, ins))
            todo.append(nxt)
        bodies[e] = fn
    return bodies, indirect


# The opcode handlers: `mov si, ss:[bp+table] / call si` in the main loop.
# 0OP at 0604, 1OP at 0624, 2OP at 0644, VAR at 0684 (32 words each for the
# last two); a zero word is an illegal opcode.
OP_TABLES = (0x604, 0x6A4)
# The status line's field printers, `call ds:[di+2]` over 8-byte records
# {ffff, printer, from col, to col}: score/moves layouts at 031E, 80-column
# at 036F (picked via the table at 02D5).
STATUS_FIELDS = (0x31E, 0x326, 0x32E, 0x36F, 0x377, 0x37F)


def entry_points(im):
    e = {0x100}
    for a in range(*OP_TABLES, 2):
        if im.word(a):
            e.add(im.word(a))
    e |= {im.word(a + 2) for a in STATUS_FIELDS}
    return e


def listing(im, bodies):
    for e in sorted(bodies):
        print(f'\n;---- fn {e:04X}')
        for a in sorted(bodies[e]):
            i = bodies[e][a]
            print(f'{a:04X} {i.raw.hex():14} {i.mnemonic} {i.op1!r}, {i.op2!r}')


def seal_fallthrough(insts):
    """lift16 lets C fall from one listed instruction to the next; where the
    real successor is not next in the list, make the edge an explicit jmp."""
    out = []
    for i, ins in enumerate(insts):
        out.append(ins)
        if ins.mnemonic in TERMINATORS or ins.mnemonic in ('jmp', 'jmp far'):
            continue
        nxt = (ins.address + ins.length) & 0xFFFF
        if i + 1 < len(insts) and insts[i + 1].address == nxt:
            continue
        j = decode16.Instruction()
        j.mnemonic, j.address, j.offset, j.length, j.raw = 'jmp', -1, ins.offset, 0, b''
        j.op1 = decode16.Operand(type=OpType.REL16, disp=nxt, size=2)
        out.append(j)
    return out


def emit(im, bodies, out):
    os.makedirs(out, exist_ok=True)
    base = PSP_SEG * 16
    names = {base + e: f'fn_{e:04X}' for e in bodies}
    lifter = Lifter(known_funcs=names, load_seg=0)
    lifter.far_base = 0
    lifter.dispatch = True
    lift16._CODE_SEG = f'{PSP_SEG:04X}'
    with open(os.path.join(out, 'interp.c'), 'w') as f:
        w = lambda t: f.write(t + NL)
        w('/* generated by tools/liftcom.py from your own _zork1.com -- do not commit */')
        w('#include "lifted.h"')
        for e in sorted(bodies):
            w(f'void fn_{e:04X}(CPU *cpu);')
        for e in sorted(bodies):
            insts = seal_fallthrough([bodies[e][a] for a in sorted(bodies[e])])
            body = lifter.lift_function(f'fn_{e:04X}', insts, base, entry_addr=e)
            if 'UNHANDLED' in body:
                print('  UNHANDLED in', f'fn_{e:04X}')
            w(body + NL)
        w(f'const uint16_t g_psp_seg = 0x{PSP_SEG:04X};')
        w('const RecompFunc g_funcs[] = {')
        for e in sorted(bodies):
            w(f'  {{0x{e:04X}, fn_{e:04X}}},')
        w('};')
        w(f'const unsigned g_func_count = {len(bodies)};')
        w(f'const unsigned g_image_len = {len(im.com)};')
        w('const uint8_t g_image[] = {')
        for i in range(0, len(im.com), 32):
            w(','.join(str(b) for b in im.com[i:i + 32]) + ',')
        w('};')
    print(f'  -> {out}/interp.c')

if __name__ == '__main__':
    im = Image(sys.argv[1] if len(sys.argv) > 1 and not sys.argv[1].startswith('-')
               else os.path.join(ROOT, 'game', 'zork1', '_zork1.com'))
    bodies, ind = walk(im, entry_points(im))
    if '--dis' in sys.argv:
        listing(im, bodies)
        sys.exit()
    print(f'{len(bodies)} functions; indirect sites: '
          + ', '.join(f'{i.address:04X}' for _, i in ind))
    emit(im, bodies, os.path.join(ROOT, 'work', 'dos', 'gen'))
