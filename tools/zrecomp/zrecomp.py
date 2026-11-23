#!/usr/bin/env python3
"""zrecomp - lift every Z-code routine of a version-3 story file to C.

Written from the Z-Machine Standards Document 1.1 (Graham Nelson).

    python zrecomp.py STORY.z3 OUT.c

The output links against src/zrt (the runtime). No Z-code is interpreted at
run time: every routine becomes a C function, every branch a goto, and a
sorted table of routine addresses serves calls through a variable.

Save/restore: all Z-machine state (locals, eval stack, call frames) lives in
runtime arrays, so a C function is only control flow. Each function takes a
`resume` pc: after a restore the runtime re-enters frame 0, which jumps to the
call it was inside and re-enters the next frame, and so on, until the top
frame jumps to the save instruction's "succeeded" branch.
"""
import sys

# --- opcode tables (V3) ------------------------------------------------------
# name, store?, branch?
OP2 = {1: ('je', 0, 1), 2: ('jl', 0, 1), 3: ('jg', 0, 1), 4: ('dec_chk', 0, 1),
       5: ('inc_chk', 0, 1), 6: ('jin', 0, 1), 7: ('test', 0, 1), 8: ('or', 1, 0),
       9: ('and', 1, 0), 10: ('test_attr', 0, 1), 11: ('set_attr', 0, 0),
       12: ('clear_attr', 0, 0), 13: ('store', 0, 0), 14: ('insert_obj', 0, 0),
       15: ('loadw', 1, 0), 16: ('loadb', 1, 0), 17: ('get_prop', 1, 0),
       18: ('get_prop_addr', 1, 0), 19: ('get_next_prop', 1, 0), 20: ('add', 1, 0),
       21: ('sub', 1, 0), 22: ('mul', 1, 0), 23: ('div', 1, 0), 24: ('mod', 1, 0)}
OP1 = {0: ('jz', 0, 1), 1: ('get_sibling', 1, 1), 2: ('get_child', 1, 1),
       3: ('get_parent', 1, 0), 4: ('get_prop_len', 1, 0), 5: ('inc', 0, 0),
       6: ('dec', 0, 0), 7: ('print_addr', 0, 0), 9: ('remove_obj', 0, 0),
       10: ('print_obj', 0, 0), 11: ('ret', 0, 0), 12: ('jump', 0, 0),
       13: ('print_paddr', 0, 0), 14: ('load', 1, 0), 15: ('not', 1, 0)}
OP0 = {0: ('rtrue', 0, 0), 1: ('rfalse', 0, 0), 2: ('print', 0, 0),
       3: ('print_ret', 0, 0), 4: ('nop', 0, 0), 5: ('save', 0, 1),
       6: ('restore', 0, 1), 7: ('restart', 0, 0), 8: ('ret_popped', 0, 0),
       9: ('pop', 0, 0), 10: ('quit', 0, 0), 11: ('new_line', 0, 0),
       12: ('show_status', 0, 0), 13: ('verify', 0, 1)}
OPV = {0: ('call', 1, 0), 1: ('storew', 0, 0), 2: ('storeb', 0, 0),
       3: ('put_prop', 0, 0), 4: ('sread', 0, 0), 5: ('print_char', 0, 0),
       6: ('print_num', 0, 0), 7: ('random', 1, 0), 8: ('push', 0, 0),
       9: ('pull', 0, 0), 10: ('split_window', 0, 0), 11: ('set_window', 0, 0),
       19: ('output_stream', 0, 0), 20: ('input_stream', 0, 0),
       21: ('sound_effect', 0, 0)}
TERMINAL = {'rtrue', 'rfalse', 'print_ret', 'ret_popped', 'ret', 'jump',
            'quit', 'restart'}
VARREF = {'inc', 'dec', 'inc_chk', 'dec_chk', 'store', 'pull', 'load'}


class Bad(Exception):
    pass


class Ins:
    __slots__ = ('pc', 'name', 'ops', 'store', 'br', 'len', 'text')


class Story:
    def __init__(self, data):
        self.m = data
        self.ver = data[0]
        if self.ver != 3:
            raise SystemExit(f'zrecomp: version {self.ver} not supported yet (V3 only)')
        w = self.w
        self.high, self.init_pc = w(4), w(6)
        self.glob, self.static = w(0x0C), w(0x0E)
        self.release, self.serial = w(2), data[0x12:0x18].decode('latin-1')
        self.flen = w(0x1A) * 2 or len(data)

    def w(self, a):
        return self.m[a] << 8 | self.m[a + 1]

    def zstr_len(self, a):
        """bytes in the encoded string at a (ends on a word with the top bit)."""
        n = a
        while True:
            if n + 1 >= len(self.m):
                raise Bad('string runs off the end')
            if self.m[n] & 0x80:
                return n + 2 - a
            n += 2

    def decode(self, pc):
        m = self.m
        if pc >= len(m):
            raise Bad('pc past end')
        i = Ins()
        i.pc, i.text = pc, None
        b = m[pc]
        pc += 1
        types = []
        if b < 0x80:                      # long form, 2OP
            num, tab = b & 0x1F, OP2
            types = [2 if b & 0x40 else 1, 2 if b & 0x20 else 1]
        elif b < 0xC0:                    # short form
            t = (b >> 4) & 3
            num = b & 0x0F
            if t == 3:
                tab = OP0
            else:
                tab, types = OP1, [t]
        else:                             # variable form
            num = b & 0x1F
            tab = OP2 if b < 0xE0 else OPV
            tb = m[pc]
            pc += 1
            for s in (6, 4, 2, 0):
                t = (tb >> s) & 3
                if t == 3:
                    break
                types.append(t)
        if num not in tab:
            raise Bad(f'illegal opcode {b:#x}')
        i.name, st, br = tab[num]
        ops = []
        for t in types:
            if t == 0:
                ops.append(('c', m[pc] << 8 | m[pc + 1]))
                pc += 2
            elif t == 1:
                ops.append(('c', m[pc]))
                pc += 1
            else:
                ops.append(('v', m[pc]))
                pc += 1
        i.ops = ops
        i.store = None
        if st:
            i.store = m[pc]
            pc += 1
        i.br = None
        if br:
            b1 = m[pc]
            pc += 1
            if b1 & 0x40:
                off = b1 & 0x3F
            else:
                off = ((b1 & 0x3F) << 8) | m[pc]
                pc += 1
                if off & 0x2000:
                    off -= 0x4000
            i.br = (bool(b1 & 0x80), off)
        if i.name in ('print', 'print_ret'):
            i.text = pc
            pc += self.zstr_len(pc)
        i.len = pc - i.pc
        # targets
        if i.br and i.br[1] not in (0, 1):
            i.br = (i.br[0], i.br[1], pc + i.br[1] - 2)
        return i


class Routine:
    def __init__(self, st, addr, main=False):
        self.addr, self.main = addr, main
        m = st.m
        if main:
            self.nloc, self.defaults, start = 0, [], addr
        else:
            self.nloc = m[addr]
            if self.nloc > 15:
                raise Bad('locals > 15')
            self.defaults = [st.w(addr + 1 + 2 * k) for k in range(self.nloc)]
            start = addr + 1 + 2 * self.nloc
        self.start = start
        self.ins = {}
        self.calls = set()
        work = [start]
        while work:
            pc = work.pop()
            if pc in self.ins:
                continue
            if pc < st.high and not main:
                raise Bad('code below high memory')
            i = st.decode(pc)
            self.ins[pc] = i
            if i.name == 'call' and i.ops and i.ops[0][0] == 'c' and i.ops[0][1]:
                self.calls.add(i.ops[0][1] * 2)
            if i.name == 'jump':
                if i.ops[0][0] != 'c':
                    raise Bad('jump through a variable')
                off = i.ops[0][1]
                off = off - 0x10000 if off & 0x8000 else off
                work.append(pc + i.len + off - 2)
                continue
            if i.br and len(i.br) == 3:
                work.append(i.br[2])
            if i.name not in TERMINAL:
                work.append(pc + i.len)
        self.end = max(p + i.len for p, i in self.ins.items())
        for p in self.ins:
            if p < start:
                raise Bad('branch before routine start')


def closure(st, routines, a):
    """add routine a and everything it calls; all-or-nothing."""
    new, work = {}, [a]
    while work:
        x = work.pop()
        if x in routines or x in new:
            continue
        r = new[x] = Routine(st, x)      # raises Bad if x isn't code
        work.extend(r.calls)
    routines.update(new)


def discover(st):
    routines = {}
    main = Routine(st, st.init_pc, main=True)
    for c in main.calls:
        closure(st, routines, c)        # constant call targets must decode
    # Sweep: routines reached only through variables sit between the ones we
    # know. Walk forward from each routine's end; a valid routine (with valid
    # callees) there is kept, otherwise skip to the next known one.
    a = min(routines)
    while True:
        a = (a + 1) & ~1
        if a not in routines:
            try:
                closure(st, routines, a)
            except (Bad, IndexError):
                later = [k for k in routines if k > a]
                if not later:
                    break
                a = min(later)
                continue
        a = routines[a].end
    return main, routines


# --- C emission ---------------------------------------------------------------
def sgn(v):
    return v - 0x10000 if v & 0x8000 else v


class Emit:
    def __init__(self, st, r):
        self.st, self.r, self.out = st, r, []
        self.resumes = []         # (resume pc, label)

    def o(self, s):
        self.out.append('    ' + s)

    def rd(self, op):
        k, v = op
        if k == 'c':
            return f'0x{v:04x}'
        if v == 0:
            return 'POP()'
        if v < 16:
            return f'L[{v - 1}]'
        return f'GV({v - 16})'

    def wr(self, var, expr):
        if var == 0:
            return f'PUSH({expr});'
        if var < 16:
            return f'L[{var - 1}] = {expr};'
        return f'SETG({var - 16}, {expr});'

    def branch(self, i, cond):
        on, off = i.br[0], i.br[1]
        c = cond if on else f'!({cond})'
        if off == 0:
            act = 'return 0;'
        elif off == 1:
            act = 'return 1;'
        else:
            act = f'goto L_{i.br[2]:05x};'
        self.o(f'if ({c}) {act}')

    def emit(self):
        r, st = self.r, self.st
        pcs = sorted(r.ins)
        targets = set()
        for i in r.ins.values():
            if i.br and len(i.br) == 3:
                targets.add(i.br[2])
            if i.name == 'jump':
                targets.add(i.pc + i.len + sgn(i.ops[0][1]) - 2)
        body = []
        for n, pc in enumerate(pcs):
            i = r.ins[pc]
            self.out = []
            self.one(i)
            if pc in targets or n == 0:
                body.append(f'L_{pc:05x}:;')
            body.append(f'    /* {pc:05x} {i.name} */')
            body.append('    {')
            body.extend(self.out)
            body.append('    }')
            nxt = pcs[n + 1] if n + 1 < len(pcs) else None
            if i.name not in TERMINAL and nxt != pc + i.len:
                body.append(f'    goto L_{pc + i.len:05x};')
                targets.add(pc + i.len)
        # labels added late (fallthrough gotos) must exist: re-scan
        lines = []
        have = set()
        for ln in body:
            if ln.startswith('L_'):
                have.add(int(ln[2:7], 16))
        out = []
        for ln in body:
            if ln.startswith('    /* '):
                p = int(ln[7:12], 16)
                if p in targets and p not in have:
                    out.append(f'L_{p:05x}:;')
                    have.add(p)
            out.append(ln)
        name = 'z_main' if r.main else f'r_{r.addr:05x}'
        lines.append(f'static zw {name}(uint32_t resume)\n{{')
        lines.append('    zw *L = zs + zfr[zfp].base; zw v = 0; (void)v; (void)L;')
        if self.resumes:
            lines.append('    switch (resume) {')
            for rp, lab in self.resumes:
                lines.append(f'    case 0x{rp:05x}: {lab}')
            lines.append('    case 0: break;')
            lines.append('    default: zbadresume(resume);')
            lines.append('    }')
        lines.extend(out)
        lines.append('}\n')
        return name, '\n'.join(lines)

    def one(self, i):
        o, rd, n = self.o, self.rd, i.name
        ops = i.ops
        # evaluate operands left to right into temps (C argument order is
        # unspecified, and a POP must happen exactly once, in order)
        indirect_ref = n in VARREF
        a = []
        for k, op in enumerate(ops):
            if indirect_ref and k == 0 and op[0] == 'c':
                a.append(None)   # direct variable number
                continue
            o(f'zw a{k} = {rd(op)};')
            a.append(f'a{k}')
        A = a
        S = lambda e: o(self.wr(i.store, e))
        s16 = lambda x: f'(int16_t){x}'

        def var_get(peek=True):
            v = ops[0]
            if v[0] == 'c':
                num = v[1]
                if num == 0:
                    return 'zs[zsp-1]' if peek else 'POP()'
                return rd(('v', num))
            return f'zvar_get({A[0]})'

        def var_set(expr):
            v = ops[0]
            if v[0] == 'c':
                num = v[1]
                if num == 0:
                    return f'zs[zsp-1] = {expr};'
                return self.wr(num, expr)
            return f'zvar_set({A[0]}, {expr});'

        if n == 'je':
            o('v = ' + ' || '.join(f'a0 == {x}' for x in A[1:]) + ';')
            self.branch(i, 'v')
        elif n == 'jl':
            self.branch(i, f'{s16("a0")} < {s16("a1")}')
        elif n == 'jg':
            self.branch(i, f'{s16("a0")} > {s16("a1")}')
        elif n in ('inc_chk', 'dec_chk'):
            d = '+' if n == 'inc_chk' else '-'
            o(f'v = (zw)({var_get()} {d} 1); {var_set("v")}')
            cmp = '>' if n == 'inc_chk' else '<'
            self.branch(i, f'(int16_t)v {cmp} {s16("a1")}')
        elif n in ('inc', 'dec'):
            d = '+' if n == 'inc' else '-'
            o(f'v = (zw)({var_get()} {d} 1); {var_set("v")}')
        elif n == 'store':
            o(var_set('a1'))
        elif n == 'load':
            S(var_get())
        elif n == 'pull':
            o('v = POP();')
            o(var_set('v'))
        elif n == 'jin':
            self.branch(i, 'zparent(a0) == a1')
        elif n == 'test':
            self.branch(i, '(a0 & a1) == a1')
        elif n == 'or':
            S('a0 | a1')
        elif n == 'and':
            S('a0 & a1')
        elif n == 'test_attr':
            self.branch(i, 'ztest_attr(a0, a1)')
        elif n == 'set_attr':
            o('zset_attr(a0, a1, 1);')
        elif n == 'clear_attr':
            o('zset_attr(a0, a1, 0);')
        elif n == 'insert_obj':
            o('zinsert(a0, a1);')
        elif n == 'loadw':
            S('RW((zw)(a0 + 2 * a1))')
        elif n == 'loadb':
            S('RB((zw)(a0 + a1))')
        elif n == 'get_prop':
            S('zget_prop(a0, a1)')
        elif n == 'get_prop_addr':
            S('zget_prop_addr(a0, a1)')
        elif n == 'get_next_prop':
            S('zget_next_prop(a0, a1)')
        elif n == 'add':
            S('(zw)(a0 + a1)')
        elif n == 'sub':
            S('(zw)(a0 - a1)')
        elif n == 'mul':
            S('(zw)(a0 * a1)')
        elif n == 'div':
            S('zdiv(a0, a1)')
        elif n == 'mod':
            S('zmod(a0, a1)')
        elif n == 'jz':
            self.branch(i, 'a0 == 0')
        elif n in ('get_sibling', 'get_child'):
            o(f'v = z{n[4:]}(a0);')
            S('v')
            self.branch(i, 'v != 0')
        elif n == 'get_parent':
            S('zparent(a0)')
        elif n == 'get_prop_len':
            S('zget_prop_len(a0)')
        elif n == 'print_addr':
            o('zprint_zstr(a0);')
        elif n == 'remove_obj':
            o('zremove(a0);')
        elif n == 'print_obj':
            o('zprint_obj(a0);')
        elif n == 'ret':
            o('return a0;')
        elif n == 'jump':
            o(f'goto L_{i.pc + i.len + sgn(ops[0][1]) - 2:05x};')
        elif n == 'print_paddr':
            o('zprint_zstr(2u * a0);')
        elif n == 'not':
            S('(zw)~a0')
        elif n == 'rtrue':
            o('return 1;')
        elif n == 'rfalse':
            o('return 0;')
        elif n == 'print':
            o(f'zprint_zstr(0x{i.text:05x});')
        elif n == 'print_ret':
            o(f'zprint_zstr(0x{i.text:05x}); zputc(13); return 1;')
        elif n == 'nop':
            pass
        elif n == 'save':
            bpc = i.pc + 1          # Quetzal: PC of the branch byte(s)
            lab = f'S_{i.pc:05x}'
            self.resumes.append((bpc, f'goto {lab};'))
            on, off = i.br[0], i.br[1]
            o(f'v = zsave(0x{bpc:05x});')
            o(f'if (0) {{ {lab}: v = 1; }}')
            self.branch(i, 'v')
        elif n == 'restore':
            o('zrestore();')          # only returns on failure
            self.branch(i, '0')
        elif n == 'restart':
            o('zrestart();')
        elif n == 'ret_popped':
            o('return POP();')
        elif n == 'pop':
            o('(void)POP();')
        elif n == 'quit':
            o('zquit();')
        elif n == 'new_line':
            o('zputc(13);')
        elif n == 'show_status':
            o('zstatus();')
        elif n == 'verify':
            self.branch(i, 'zverify()')
        elif n == 'call':
            ret = i.pc + i.len
            lab = f'R_{ret:05x}'
            args = ', '.join(A[1:]) or '0'
            nargs = len(A) - 1
            o(f'{{ zw av[] = {{{args}}};')
            if ops[0][0] == 'c':
                tgt = ops[0][1] * 2
                if tgt == 0:
                    o('  v = 0; }')
                else:
                    o(f'  v = zcall(&RT_{tgt:05x}, 0x{ret:05x}, {i.store}, av, {nargs}); }}')
            else:
                o(f'  v = zcall(zlookup(a0), 0x{ret:05x}, {i.store}, av, {nargs}); }}')
            self.resumes.append((ret, f'v = zresume_child(); goto {lab};'))
            o(f'{lab}: {self.wr(i.store, "v")}')
        elif n == 'storew':
            o('zstorew((zw)(a0 + 2 * a1), a2);')
        elif n == 'storeb':
            o('zstoreb((zw)(a0 + a1), (uint8_t)a2);')
        elif n == 'put_prop':
            o('zput_prop(a0, a1, a2);')
        elif n == 'sread':
            o('zsread(a0, a1);')
        elif n == 'print_char':
            o('zputc(a0);')
        elif n == 'print_num':
            o('zprint_num((int16_t)a0);')
        elif n == 'random':
            S('zrandom((int16_t)a0)')
        elif n == 'push':
            o('PUSH(a0);')
        elif n == 'split_window':
            o('zsplit(a0);')
        elif n == 'set_window':
            o('zset_window(a0);')
        elif n == 'output_stream':
            o(f'zoutput_stream((int16_t)a0, {A[1] if len(A) > 1 else 0});')
        elif n in ('input_stream', 'sound_effect'):
            o(f'/* {n}: ignored */')
        else:
            raise SystemExit(f'zrecomp: no emitter for {n}')


def main():
    if len(sys.argv) != 3:
        raise SystemExit(__doc__)
    data = open(sys.argv[1], 'rb').read()
    st = Story(data)
    zmain, routines = discover(st)
    out = ['/* Generated by zrecomp from a story file. Do not commit. */',
           '#include "zrt.h"', '']
    order = [zmain] + [routines[a] for a in sorted(routines)]
    for r in order:
        name = 'z_main' if r.main else f'r_{r.addr:05x}'
        out.append(f'static zw {name}(uint32_t resume);')
    for r in order[1:]:
        d = ', '.join(f'0x{x:04x}' for x in r.defaults) or '0'
        out.append(f'static const zroutine RT_{r.addr:05x} = '
                   f'{{0x{r.addr:05x}, r_{r.addr:05x}, {r.nloc}, {{{d}}}}};')
    out.append('const zroutine RT_MAIN = {0, z_main, 0, {0}};')
    out.append('')
    for r in order:
        out.append(Emit(st, r).emit()[1])
    out.append('const zroutine *const zroutines[] = {')
    for r in order[1:]:
        out.append(f'    &RT_{r.addr:05x},')
    out.append('};')
    out.append(f'const int zroutine_count = {len(order) - 1};')
    out.append(f'const unsigned zstory_release = {st.release};')
    out.append(f'const char zstory_serial[] = "{st.serial}";')
    out.append(f'const unsigned zstory_checksum = 0x{st.w(0x1C):04x};')
    open(sys.argv[2], 'w').write('\n'.join(out) + '\n')
    print(f'zrecomp: R{st.release}/S{st.serial}: {len(routines)} routines + main, '
          f'{sum(len(r.ins) for r in order)} instructions -> {sys.argv[2]}')


if __name__ == '__main__':
    main()
