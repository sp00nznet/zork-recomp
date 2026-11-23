/* zrt - runtime for story files lifted to C by zrecomp (Z-machine V3).
 *
 * Owns what the lifted code can't: memory, the object table, text, the
 * tokeniser, the status line, save/restore (Quetzal 1.4), random numbers.
 * Written from the Z-Machine Standards Document 1.1 and the Quetzal spec.
 * MIT licensed, see LICENSE. */
#include "zrt.h"
#include <ctype.h>
#include <setjmp.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#ifdef _WIN32
#include <io.h>
#include <windows.h>
#define isatty _isatty
#define fileno _fileno
#else
#include <unistd.h>
#endif

#define STACK 4096
#define FRAMES 256
uint8_t *zm;
static uint8_t *zorig;               /* the story as loaded (restart, verify, CMem) */
static long zlen;
zw zs[STACK];
int zsp, zfp, znf;
zframe zfr[FRAMES];
zw zglobals;
static zw zobjs, zabbr, zdict, zstatic;
static uint32_t zsavepc;
static jmp_buf zjmp;

static FILE *script_in, *transcript, *scr;
static int tty_out, width = 79;   /* M2 breaks lines at 78 characters */
static const char *story_path;

static void fatal(const char *fmt, unsigned a)
{
    fflush(stdout);
    fprintf(stderr, "zrt: fatal: ");
    fprintf(stderr, fmt, a);
    fprintf(stderr, "\n");
    exit(2);
}

/* --- memory, variables, calls --------------------------------------------- */
void zstorew(zw a, zw v)
{
    if ((uint32_t)a + 1 >= zstatic) fatal("storew to static memory %04x", a);
    zm[a] = v >> 8;
    zm[a + 1] = v & 0xFF;
}
void zstoreb(zw a, uint8_t v)
{
    if (a >= zstatic) fatal("storeb to static memory %04x", a);
    zm[a] = v;
}
zw zdiv(zw a, zw b)
{
    if (!b) fatal("division by zero%s", 0);
    return (zw)((int16_t)a / (int16_t)b);
}
zw zmod(zw a, zw b)
{
    if (!b) fatal("division by zero%s", 0);
    return (zw)((int16_t)a % (int16_t)b);
}
zw zvar_get(zw n)
{
    if (n == 0) return zs[zsp - 1];
    if (n < 16) return zs[zfr[zfp].base + n - 1];
    return GV(n - 16);
}
void zvar_set(zw n, zw v)
{
    if (n == 0) zs[zsp - 1] = v;
    else if (n < 16) zs[zfr[zfp].base + n - 1] = v;
    else SETG(n - 16, v);
}

static zw zrun(int k, uint32_t pc)
{
    zw v;
    zfp = k;
    v = zfr[k].r->fn(pc);
    zsp = zfr[k].base;
    znf = k;
    zfp = k - 1;
    return v;
}
zw zcall(const zroutine *r, uint32_t retpc, int store, const zw *av, int n)
{
    int k, i;
    if (!r) return 0;                   /* call 0 returns false */
    if (znf >= FRAMES || zsp + 15 >= STACK) fatal("call stack overflow%s", 0);
    k = znf++;
    zfr[k].r = r;
    zfr[k].retpc = retpc;
    zfr[k].store = store;
    zfr[k].argc = n;
    zfr[k].base = zsp;
    for (i = 0; i < r->nloc; i++) zs[zsp++] = i < n ? av[i] : r->def[i];
    return zrun(k, 0);
}
/* After a restore: re-enter the frame above the current one at the point it
 * was suspended (its callee's return pc, or the save for the top frame). */
zw zresume_child(void)
{
    int k = zfp + 1;
    return zrun(k, k + 1 < znf ? zfr[k + 1].retpc : zsavepc);
}
static int cmp_routine(const void *key, const void *el)
{
    uint32_t a = *(const uint32_t *)key, b = (*(const zroutine *const *)el)->addr;
    return a < b ? -1 : a > b;
}
const zroutine *zlookup(zw packed)
{
    uint32_t a = 2u * packed;
    const zroutine *const *r;
    if (!packed) return NULL;
    r = bsearch(&a, zroutines, zroutine_count, sizeof *zroutines, cmp_routine);
    if (!r) fatal("call through a variable to %05x: not a routine zrecomp found", a);
    return *r;
}
static const zroutine *routine_at(uint32_t pc)  /* the routine containing pc */
{
    int lo = 0, hi = zroutine_count - 1, best = -1;
    while (lo <= hi) {
        int mid = (lo + hi) / 2;
        if (zroutines[mid]->addr <= pc) best = mid, lo = mid + 1;
        else hi = mid - 1;
    }
    return best < 0 ? NULL : zroutines[best];
}
void zbadresume(uint32_t pc) { fatal("restore: no resume point at %05x", pc); }

/* --- objects (V3: 255 objects, 32 attributes, 9-byte entries) ---------------- */
static zw obj(zw o)
{
    if (!o || o > 255) fatal("bad object %u", o);
    return (zw)(zobjs + 62 + (o - 1) * 9);
}
zw zparent(zw o) { return o ? RB(obj(o) + 4) : 0; }
zw zsibling(zw o) { return o ? RB(obj(o) + 5) : 0; }
zw zchild(zw o) { return o ? RB(obj(o) + 6) : 0; }
int ztest_attr(zw o, zw a) { return o && (RB(obj(o) + a / 8) & (0x80 >> (a & 7))) != 0; }
void zset_attr(zw o, zw a, int on)
{
    zw p;
    if (!o) return;
    p = (zw)(obj(o) + a / 8);
    if (on) zm[p] |= 0x80 >> (a & 7);
    else zm[p] &= ~(0x80 >> (a & 7));
}
void zremove(zw o)
{
    zw e, par, c;
    if (!o) return;
    e = obj(o);
    par = zm[e + 4];
    if (!par) return;
    c = zm[obj(par) + 6];
    if (c == o) zm[obj(par) + 6] = zm[e + 5];
    else {
        while (zm[obj(c) + 5] != o) c = zm[obj(c) + 5];
        zm[obj(c) + 5] = zm[e + 5];
    }
    zm[e + 4] = zm[e + 5] = 0;
}
void zinsert(zw o, zw d)
{
    if (!o || !d) return;
    zremove(o);
    zm[obj(o) + 5] = zm[obj(d) + 6];
    zm[obj(d) + 6] = (uint8_t)o;
    zm[obj(o) + 4] = (uint8_t)d;
}
static zw props(zw o)
{
    zw p = RW(obj(o) + 7);
    return (zw)(p + 1 + 2 * RB(p));
}
static zw find_prop(zw o, zw n)       /* address of the size byte, or 0 */
{
    zw p;
    if (!o) return 0;
    for (p = props(o); RB(p); p = (zw)(p + 2 + (RB(p) >> 5)))
        if ((RB(p) & 31) == n) return p;
    return 0;
}
zw zget_prop(zw o, zw n)
{
    zw p = find_prop(o, n);
    if (!p) return RW(zobjs + 2 * (n - 1));
    return (RB(p) >> 5) ? RW(p + 1) : RB(p + 1);
}
zw zget_prop_addr(zw o, zw n)
{
    zw p = find_prop(o, n);
    return p ? (zw)(p + 1) : 0;
}
zw zget_prop_len(zw a) { return a ? (zw)((RB(a - 1) >> 5) + 1) : 0; }
zw zget_next_prop(zw o, zw n)
{
    zw p;
    if (!o) return 0;
    if (!n) return RB(props(o)) & 31;
    p = find_prop(o, n);
    if (!p) fatal("get_next_prop: no property %u", n);
    p = (zw)(p + 2 + (RB(p) >> 5));
    return RB(p) & 31;
}
void zput_prop(zw o, zw n, zw v)
{
    zw p = find_prop(o, n);
    if (!p) fatal("put_prop: no property %u", n);
    if (RB(p) >> 5) zstorew((zw)(p + 1), v);
    else zstoreb((zw)(p + 1), (uint8_t)v);
}

/* --- output ------------------------------------------------------------------
 * Stream 1 is buffered a line at a time and broken at the last space before
 * the margin, as Infocom's interpreters do; stream 3 (memory) bypasses it. */
static char line[512];
static int llen;
static zw mem_tab[16];
static int mem_depth;

static void out_raw(const char *s, size_t n)
{
    fwrite(s, 1, n, stdout);
    if (transcript) fwrite(s, 1, n, transcript);
    if (scr && (RB(0x11) & 1)) fwrite(s, 1, n, scr);
}
static void flush_line(int nl)
{
    out_raw(line, llen);
    if (nl) out_raw("\n", 1);
    llen = 0;
}
void zputc(zw c)
{
    if (mem_depth) {
        zw t = mem_tab[mem_depth - 1], n = RW(t);
        zstoreb((zw)(t + 2 + n), (uint8_t)c);
        zstorew(t, (zw)(n + 1));
        return;
    }
    if (c == 13 || c == 10) { flush_line(1); return; }
    if (c < 32 || c > 126) return;
    line[llen++] = (char)c;
    if (llen >= width) {                  /* break at the last space */
        int sp = llen - 1;
        while (sp > 0 && line[sp] != ' ') sp--;
        if (c == ' ') { llen--; flush_line(1); return; }
        if (sp == 0) { flush_line(1); return; }
        {
            char rest[512];
            int rl = llen - sp - 1;
            memcpy(rest, line + sp + 1, rl);
            llen = sp;
            flush_line(1);
            memcpy(line, rest, rl);
            llen = rl;
        }
    }
}
static void puts_z(const char *s) { while (*s) zputc((uint8_t)*s++); }
void zprint_num(int16_t n)
{
    char b[8];
    snprintf(b, sizeof b, "%d", n);
    puts_z(b);
}

static const char A2[] = " \n0123456789.,!?_#'\"/\\-:()";
static void zstr(uint32_t a, int abbrev_ok)
{
    int shift = 0, esc = 0, escv = 0, abbr = 0;
    for (;;) {
        zw w = (zw)(zm[a] << 8 | zm[a + 1]);   /* strings live above 64K */
        int k;
        a += 2;
        for (k = 10; k >= 0; k -= 5) {
            int c = (w >> k) & 31;
            if (esc) {
                escv = escv << 5 | c;
                if (++esc == 3) { zputc(escv); esc = 0; }
            } else if (abbr) {
                if (!abbrev_ok) fatal("nested abbreviation%s", 0);
                zstr(2u * RW(zabbr + 2 * (32 * (abbr - 1) + c)), 0);
                abbr = 0;
            } else if (c == 0) {
                zputc(' ');
            } else if (c <= 3) {
                abbr = c;
            } else if (c <= 5) {
                shift = c - 3;
                continue;
            } else if (shift == 2 && c == 6) {
                esc = 1, escv = 0;
            } else if (shift == 2 && c == 7) {
                zputc(13);
            } else if (shift == 2) {
                zputc((uint8_t)A2[c - 6]);
            } else {
                zputc((zw)((shift ? 'A' : 'a') + c - 6));
            }
            shift = 0;
        }
        if (w & 0x8000) break;
    }
}
void zprint_zstr(uint32_t a) { zstr(a, 1); }
void zprint_obj(zw o)
{
    if (o) zstr(RW(obj(o) + 7) + 1u, 1);
}

static int status_rows;
void zstatus(void)
{
    char room[128], right[40];
    int save_len = llen, save_depth = mem_depth;
    char save[512];
    zw g1 = GV(1), g2 = GV(2);
    if (!tty_out) return;
    /* render the room name through the normal decoder into a scratch line */
    memcpy(save, line, llen);
    llen = 0;
    mem_depth = 0;
    {
        FILE *t = transcript, *s = scr;
        transcript = scr = NULL;
        zprint_obj(GV(0));
        transcript = t, scr = s;
    }
    memcpy(room, line, llen < 127 ? llen : 127);
    room[llen < 127 ? llen : 127] = 0;
    memcpy(line, save, save_len);
    llen = save_len;
    mem_depth = save_depth;
    {   /* M2's layout: " room", Score at column 50, Moves at column 67 */
        char bar[81];
        memset(bar, ' ', 80);
        bar[80] = 0;
        memcpy(bar + 1, room, strlen(room) < 47 ? strlen(room) : 47);
        if (RB(1) & 2)
            snprintf(right, sizeof right, "Time: %d:%02d %s", (g1 + 11) % 12 + 1, g2,
                     g1 >= 12 ? "pm" : "am");
        else
            snprintf(right, sizeof right, "Score: %-10dMoves: %d", (int16_t)g1, g2);
        memcpy(bar + 49, right, strlen(right));
        printf("7[1;1H[7m%s[0m8", bar);
    }
    fflush(stdout);
    status_rows = 1;
}
void zsplit(zw lines) { (void)lines; }        /* ponytail: V3 upper window unused by Zork */
void zset_window(zw w) { (void)w; }
void zoutput_stream(int16_t s, zw table)
{
    if (s == 3) {
        if (mem_depth == 16) fatal("stream 3 nested too deep%s", 0);
        mem_tab[mem_depth++] = table;
        zstorew(table, 0);
    } else if (s == -3) {
        if (mem_depth) mem_depth--;
    } else if (s == 2 || s == -2) {
        zm[0x11] = (uint8_t)((zm[0x11] & ~1) | (s > 0));
    }
}

/* --- input ----------------------------------------------------------------- */
static int read_line(char *buf, int max)
{
    int n;
    if (script_in) {
        if (!fgets(buf, max, script_in)) zquit();   /* script done */
        else {
            buf[strcspn(buf, "\r\n")] = 0;
            fputs(buf, stdout);
            fputs("\n", stdout);
            goto got;
        }
    }
    if (!script_in && !fgets(buf, max, stdin)) zquit();
    buf[strcspn(buf, "\r\n")] = 0;
    if (!tty_out) { fputs(buf, stdout); fputs("\n", stdout); }
got:
    if (transcript) fprintf(transcript, "%s\n", buf);
    if (scr && (RB(0x11) & 1)) fprintf(scr, "%s\n", buf);
    n = (int)strlen(buf);
    return n;
}
static void encode(const char *w, int n, uint8_t out[4])
{
    int z[6], k = 0, i;
    for (i = 0; i < n && k < 6; i++) {
        int c = (uint8_t)w[i];
        const char *p;
        if (c >= 'a' && c <= 'z') z[k++] = c - 'a' + 6;
        else if (c != ' ' && c != '\n' && (p = strchr(A2 + 2, c)) && c) {
            z[k++] = 5;
            if (k < 6) z[k++] = (int)(p - A2) + 6;
        } else {
            z[k++] = 5;
            if (k < 6) z[k++] = 6;
            if (k < 6) z[k++] = c >> 5;
            if (k < 6) z[k++] = c & 31;
        }
    }
    while (k < 6) z[k++] = 5;
    out[0] = (uint8_t)(z[0] << 2 | z[1] >> 3);
    out[1] = (uint8_t)(z[1] << 5 | z[2]);
    out[2] = (uint8_t)(0x80 | z[3] << 2 | z[4] >> 3);
    out[3] = (uint8_t)(z[4] << 5 | z[5]);
}
static zw lookup(const char *w, int n)
{
    uint8_t key[4];
    zw ns = RB(zdict), el = RB(zdict + 1 + ns), cnt = RW(zdict + 2 + ns);
    zw base = (zw)(zdict + 4 + ns);
    int lo = 0, hi = (int16_t)cnt - 1;
    encode(w, n, key);
    while (lo <= hi) {
        int mid = (lo + hi) / 2, c;
        zw e = (zw)(base + mid * el);
        c = memcmp(key, zm + e, 4);
        if (!c) return e;
        if (c < 0) hi = mid - 1;
        else lo = mid + 1;
    }
    return 0;
}
void zsread(zw text, zw parse)
{
    char buf[256];
    int max = RB(text) - 1, n, i, words = 0;
    zw ns = RB(zdict);
    zstatus();
    flush_line(0);
    fflush(stdout);
    n = read_line(buf, sizeof buf);
    if (n > max) n = max;
    for (i = 0; i < n; i++) zstoreb((zw)(text + 1 + i), (uint8_t)tolower((uint8_t)buf[i]));
    zstoreb((zw)(text + 1 + n), 0);
    /* tokenise: spaces split, each separator is a word of its own */
    for (i = 0; i < n && words < RB(parse);) {
        int s = i, sep;
        char c = (char)RB(text + 1 + i);
        if (c == ' ') { i++; continue; }
        sep = memchr(zm + zdict + 1, c, ns) != NULL;
        if (!sep)
            while (i < n && RB(text + 1 + i) != ' ' &&
                   !memchr(zm + zdict + 1, RB(text + 1 + i), ns)) i++;
        else i++;
        {
            zw e = (zw)(parse + 2 + 4 * words);
            zstorew(e, lookup((const char *)zm + text + 1 + s, i - s));
            zstoreb((zw)(e + 2), (uint8_t)(i - s));
            zstoreb((zw)(e + 3), (uint8_t)(s + 1));
            words++;
        }
    }
    zstoreb((zw)(parse + 1), (uint8_t)words);
}

/* --- random ----------------------------------------------------------------
 * The same generator as Infocom's IBM PC interpreter (M2), seeded the way it
 * is: s0 = hours:minutes, s1 = seconds:hundredths. Headless runs use the
 * fixed clock 12:00:00.00, as the lifted M2 build does, so both match. */
static zw s0 = 0x0C00, s1 = 0;
zw zrandom(int16_t n)
{
    zw a = s0, b = s1, r = (zw)(n & 0xFF);
    if (n <= 0) {                         /* reseed (Standard 1.1 2.4) */
        s0 = (zw)-n, s1 = 0;
        return 0;
    }
    if (!r) fatal("random(%u): M2 divides by the low byte", n);
    s1 = a;
    s0 = (zw)(a ^ ((b >> 1) | ((a & 1) << 15)));
    return (zw)((s0 & 0xEFFF) % r + 1);
}

int zverify(void)
{
    zw sum = 0;
    long i, end = 2L * ((zorig[0x1A] << 8) | zorig[0x1B]);
    if (end > zlen) end = zlen;
    for (i = 0x40; i < end; i++) sum += zorig[i];
    return sum == ((zorig[0x1C] << 8) | zorig[0x1D]);
}

/* --- save / restore: Quetzal -------------------------------------------------- */
static char save_name[260] = "zork1.qzl";
static int ask_file(const char *verb)
{
    char b[260];
    flush_line(0);
    printf("%s file name (default %s): ", verb, save_name);
    fflush(stdout);
    if (script_in) {
        if (!fgets(b, sizeof b, script_in)) return 0;
        printf("%s", b);
    } else if (!fgets(b, sizeof b, stdin)) return 0;
    b[strcspn(b, "\r\n")] = 0;
    if (transcript) fprintf(transcript, "%s file name (default %s): %s\n", verb, save_name, b);
    if (b[0]) snprintf(save_name, sizeof save_name, "%s", b);
    return 1;
}
static void put32(FILE *f, uint32_t v) { fputc(v >> 24, f); fputc(v >> 16 & 255, f); fputc(v >> 8 & 255, f); fputc(v & 255, f); }
static void put16(FILE *f, zw v) { fputc(v >> 8, f); fputc(v & 255, f); }
zw zsave(uint32_t pc)
{
    FILE *f;
    long start, cm, stk, end;
    int k;
    uint32_t i, run;
    if (!ask_file("Save") || !(f = fopen(save_name, "wb"))) return 0;
    fwrite("FORM\0\0\0\0IFZS", 1, 12, f);
    fwrite("IFhd", 1, 4, f); put32(f, 13);
    fwrite(zm + 2, 1, 2, f); fwrite(zm + 0x12, 1, 6, f); fwrite(zm + 0x1C, 1, 2, f);
    fputc(pc >> 16, f); fputc(pc >> 8 & 255, f); fputc(pc & 255, f); fputc(0, f);
    /* CMem: XOR with the original, runs of zero as 0 + (count-1) */
    fwrite("CMem", 1, 4, f); cm = ftell(f); put32(f, 0);
    for (i = 0, run = 0; i < zstatic; i++) {
        uint8_t x = zm[i] ^ zorig[i];
        if (!x) { run++; continue; }
        while (run) { uint32_t r = run > 256 ? 256 : run; fputc(0, f); fputc(r - 1, f); run -= r; }
        fputc(x, f);
    }
    end = ftell(f);
    if ((end - cm - 4) & 1) fputc(0, f);
    fseek(f, cm, SEEK_SET); put32(f, (uint32_t)(end - cm - 4)); fseek(f, 0, SEEK_END);
    fwrite("Stks", 1, 4, f); stk = ftell(f); put32(f, 0);
    for (k = 0; k < znf; k++) {
        int nl = zfr[k].r->nloc, top = k + 1 < znf ? zfr[k + 1].base : zsp, j;
        int ev = top - zfr[k].base - nl;
        uint32_t rp = k ? zfr[k].retpc : 0;
        fputc(rp >> 16, f); fputc(rp >> 8 & 255, f); fputc(rp & 255, f);
        fputc(nl, f); fputc(k ? zfr[k].store : 0, f);
        fputc(k ? (1 << zfr[k].argc) - 1 : 0, f);
        put16(f, (zw)ev);
        for (j = 0; j < nl + ev; j++) put16(f, zs[zfr[k].base + j]);
    }
    end = ftell(f);
    fseek(f, stk, SEEK_SET); put32(f, (uint32_t)(end - stk - 4));
    fseek(f, 4, SEEK_SET); put32(f, (uint32_t)(end - 8));
    fclose(f);
    return 1;
}
static uint32_t get32(const uint8_t *p) { return (uint32_t)p[0] << 24 | p[1] << 16 | p[2] << 8 | p[3]; }
void zrestore(void)
{
    FILE *f;
    uint8_t *d, *p, *e, *mem = NULL, *stks = NULL;
    long n;
    uint32_t pc = 0, memlen = 0, stklen = 0;
    int cmem = 0, ok = 0;
    if (!ask_file("Restore") || !(f = fopen(save_name, "rb"))) return;
    fseek(f, 0, SEEK_END); n = ftell(f); fseek(f, 0, SEEK_SET);
    d = malloc(n);
    if (fread(d, 1, n, f) != (size_t)n) n = 0;
    fclose(f);
    if (n < 12 || memcmp(d, "FORM", 4) || memcmp(d + 8, "IFZS", 4)) { free(d); return; }
    for (p = d + 12, e = d + n; p + 8 <= e;) {
        uint32_t len = get32(p + 4);
        if (!memcmp(p, "IFhd", 4)) {
            ok = !memcmp(p + 8, zorig + 2, 2) && !memcmp(p + 10, zorig + 0x12, 6) &&
                 !memcmp(p + 16, zorig + 0x1C, 2);
            pc = (uint32_t)p[18] << 16 | p[19] << 8 | p[20];
        } else if (!memcmp(p, "CMem", 4) || !memcmp(p, "UMem", 4)) {
            mem = p + 8, memlen = len, cmem = p[0] == 'C';
        } else if (!memcmp(p, "Stks", 4)) {
            stks = p + 8, stklen = len;
        }
        p += 8 + len + (len & 1);
    }
    if (!ok || !mem || !stks) { free(d); return; }
    {
        zw flags2 = RW(0x10);
        uint32_t i = 0, j;
        if (cmem) {
            memcpy(zm, zorig, zstatic);
            for (j = 0; j < memlen && i < zstatic; j++) {
                if (mem[j]) zm[i++] ^= mem[j];
                else if (++j < memlen) i += mem[j] + 1u;
            }
        } else memcpy(zm, mem, memlen < zstatic ? memlen : zstatic);
        zm[0x10] = flags2 >> 8; zm[0x11] = flags2 & 255;
    }
    /* rebuild frames; frame k>0 runs the routine holding frame k+1's return pc */
    {
        uint8_t *q = stks, *qe = stks + stklen;
        uint32_t rets[FRAMES];
        int k = 0, j;
        zsp = 0;
        while (q < qe && k < FRAMES) {
            int nl = q[3] & 15, ev = q[6] << 8 | q[7], args = q[5];
            rets[k] = (uint32_t)q[0] << 16 | q[1] << 8 | q[2];
            zfr[k].store = q[4];
            zfr[k].base = zsp;
            for (zfr[k].argc = 0; args & 1; args >>= 1) zfr[k].argc++;
            q += 8;
            for (j = 0; j < nl + ev; j++, q += 2) zs[zsp++] = (zw)(q[0] << 8 | q[1]);
            zfr[k].retpc = rets[k];
            k++;
        }
        znf = k;
        zfr[0].r = &RT_MAIN;
        for (j = 1; j < znf; j++) {
            uint32_t at = j + 1 < znf ? zfr[j + 1].retpc : pc;
            zfr[j].r = routine_at(at);
            if (!zfr[j].r) fatal("restore: no routine holds %05x", at);
        }
    }
    zsavepc = pc;
    free(d);
    longjmp(zjmp, 2);
}

static void reset_memory(void)
{
    zw flags2 = zm ? RW(0x10) : 0;
    memcpy(zm, zorig, zlen);
    zm[0x10] = flags2 >> 8; zm[0x11] = (flags2 & 255) | (zorig[0x11] & ~1);
    zm[1] &= ~0x10;                      /* status line available */
    zm[1] |= 0x20;                       /* split screen available */
}
void zrestart(void)
{
    flush_line(0);
    longjmp(zjmp, 1);
}
void zquit(void)
{
    flush_line(llen > 0);
    if (tty_out) printf("[r");
    fflush(stdout);
    if (transcript) fclose(transcript);
    exit(0);
}

int main(int argc, char **argv)
{
    const char *game = "game/zork1", *tr = NULL, *sc = NULL;
    char path[600];
    FILE *f;
    int i, r, rows = 25, seeded = 0;
    for (i = 1; i < argc; i++) {
        if (!strcmp(argv[i], "--game") && i + 1 < argc) game = argv[++i];
        else if (!strcmp(argv[i], "--story") && i + 1 < argc) story_path = argv[++i];
        else if (!strcmp(argv[i], "--script") && i + 1 < argc) sc = argv[++i];
        else if (!strcmp(argv[i], "--transcript") && i + 1 < argc) tr = argv[++i];
        else if (!strcmp(argv[i], "--width") && i + 1 < argc) width = atoi(argv[++i]);
        else if (!strcmp(argv[i], "--seed") && i + 1 < argc) s0 = (zw)strtoul(argv[++i], NULL, 0), seeded = 1;
        else {
            fprintf(stderr, "usage: %s [--game DIR | --story FILE] [--script FILE] "
                            "[--transcript FILE] [--seed N]\n", argv[0]);
            return 1;
        }
    }
    if (!story_path) {
        snprintf(path, sizeof path, "%s/data/zork1.dat", game);
        story_path = path;
    }
    if (!(f = fopen(story_path, "rb"))) { fprintf(stderr, "zrt: can't open %s\n", story_path); return 1; }
    fseek(f, 0, SEEK_END); zlen = ftell(f); fseek(f, 0, SEEK_SET);
    zorig = malloc(65536 + zlen); zm = malloc(65536 + zlen);
    memset(zorig, 0, 65536 + zlen);
    if (fread(zorig, 1, zlen, f) != (size_t)zlen) return 1;
    fclose(f);
    if (((zorig[2] << 8) | zorig[3]) != zstory_release || memcmp(zorig + 0x12, zstory_serial, 6) ||
        ((zorig[0x1C] << 8) | zorig[0x1D]) != zstory_checksum) {
        fprintf(stderr, "zrt: %s is not the story this build was lifted from (R%u/S%s)\n",
                story_path, zstory_release, zstory_serial);
        return 1;
    }
    if (sc && !(script_in = fopen(sc, "r"))) { fprintf(stderr, "zrt: can't open %s\n", sc); return 1; }
    if (tr && !(transcript = fopen(tr, "w"))) { fprintf(stderr, "zrt: can't write %s\n", tr); return 1; }
    tty_out = !sc && isatty(fileno(stdout));
    if (!sc && !seeded) {                 /* live play: seed from the clock like M2 */
        time_t t = time(NULL);
        struct tm *tm = localtime(&t);
        s0 = (zw)(tm->tm_hour << 8 | tm->tm_min), s1 = (zw)(tm->tm_sec << 8);
    }
#ifdef _WIN32
    if (tty_out) {
        HANDLE h = GetStdHandle(STD_OUTPUT_HANDLE);
        DWORD m;
        if (GetConsoleMode(h, &m)) SetConsoleMode(h, m | 4 /* VT processing */);
        printf("\033[2J\033[2;1H");
    }
#endif
    zglobals = (zw)((zorig[0x0C] << 8) | zorig[0x0D]);
    zobjs = (zw)((zorig[0x0A] << 8) | zorig[0x0B]);
    zabbr = (zw)((zorig[0x18] << 8) | zorig[0x19]);
    zdict = (zw)((zorig[0x08] << 8) | zorig[0x09]);
    zstatic = (zw)((zorig[0x0E] << 8) | zorig[0x0F]);
    memset(zm, 0, 65536 + zlen);
    r = setjmp(zjmp);
    if (r == 2) {                         /* restored: re-enter every frame */
        zfp = 0;
        zrun(0, znf > 1 ? zfr[1].retpc : zsavepc);
    } else {
        reset_memory();
        zsp = 0;
        znf = 1;
        zfr[0].r = &RT_MAIN;
        zfr[0].base = 0;
        zfr[0].retpc = 0;
        zrun(0, 0);
    }
    zquit();
    return 0;
}
