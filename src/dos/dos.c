/*
 * dos.c - the PC that Infocom's interpreter (lifted by tools/liftcom.py) runs on.
 *
 * Just what the M2 interpreter touches: DOS console, buffered line input,
 * files, time, version; BIOS scroll/video mode; printer status. The console is
 * an 80x25 text screen that understands the ANSI escapes the game expects from
 * NNANSI (cursor position, colours). A line enters the transcript at the moment
 * the interpreter scrolls the main window up over it -- so the status line
 * (row 1, never scrolled) and **MORE** (printed on the fresh bottom row, then
 * erased) never do.
 *
 *   zork_dos [--game DIR] [--script FILE] [--transcript FILE]
 *
 * --script: input lines from FILE, **MORE** dismissed, fixed clock
 * (12:00:00.00), exit at the end of the file. Without it, play is
 * interactive: a terminal gets the screen repainted with VT escapes; a pipe
 * gets the transcript stream on stdout.
 */
#include "lifted.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#ifdef _WIN32
#include <conio.h>
#include <io.h>
#include <windows.h>
#define isatty _isatty
#define fileno _fileno
#else
#include <unistd.h>
#endif

#define ROWS 25
#define COLS 80

static const char *g_game = "game/zork1";
static FILE *g_script, *g_tx, *g_prn;
static int g_tty;                     /* stdout is a terminal: repaint the screen */
static int g_trace;                   /* ZDOS_TRACE=1: DOS calls, escapes, scrolls, final screen on stderr */
static unsigned g_clock;              /* script mode: emulated hundredths since 12:00 */

/* ------------------------------------------------------------------ screen */
static uint8_t scr[ROWS][COLS], att[ROWS][COLS], used[ROWS];   /* used: written since cleared */
static int cur_r, cur_c, cur_a = 0x07, dirty = 1, tx_started;

/* One line of the main window into the transcript. The window starts out
 * blank and the game writes at its bottom, so rows nobody wrote before the
 * first text are not lines; every row after it is (a blank one included). */
static void tx_line(int r, int eol)
{
    if (!used[r] && !tx_started) return;
    tx_started = 1;
    int n = COLS;
    while (n && scr[r][n - 1] == ' ') n--;
    if (g_tx) { fwrite(scr[r], 1, n, g_tx); if (eol) fputc('\n', g_tx); fflush(g_tx); }
    if (!g_tty && !g_script) { fwrite(scr[r], 1, n, stdout); fputc('\n', stdout); fflush(stdout); }
}

static void scroll(int top, int left, int bot, int right, int n, uint8_t a)
{
    if (bot >= ROWS) bot = ROWS - 1;
    if (right >= COLS) right = COLS - 1;
    if (top > bot || left > right) return;
    int h = bot - top + 1;
    if (n == 0 || n > h) n = h;
    else if (top > 0) for (int i = 0; i < n; i++) tx_line(top + i, 1); /* lines leaving the main window */
    for (int r = top; r <= bot; r++)
        for (int c = left; c <= right; c++) {
            int s = r + n;
            scr[r][c] = s <= bot ? scr[s][c] : ' ';
            att[r][c] = s <= bot ? att[s][c] : a;
        }
    for (int r = top; r <= bot; r++) used[r] = r + n <= bot ? used[r + n] : 0;
    dirty = 1;
}

/* NNANSI: ESC [ r ; c H and ESC [ a ; b m are all the game sends. */
static int esc_state, esc_n, esc_p[8], sv_r, sv_c;

static void sgr(int p)
{
    static const uint8_t pc[8] = {0, 4, 2, 6, 1, 5, 3, 7};    /* ANSI -> CGA colour */
    if (p == 0) cur_a = 0x07;
    else if (p == 7) cur_a = 0x70;
    else if (p >= 30 && p <= 37) cur_a = (cur_a & 0xF0) | pc[p - 30];
    else if (p >= 40 && p <= 47) cur_a = (cur_a & 0x0F) | pc[p - 40] << 4;
}

static void con_put(uint8_t ch)
{
    if (esc_state == 1) { esc_state = ch == '[' ? 2 : 0; esc_n = 0; memset(esc_p, 0, sizeof esc_p); return; }
    if (esc_state == 2) {
        if (ch >= '0' && ch <= '9') { esc_p[esc_n] = esc_p[esc_n] * 10 + ch - '0'; return; }
        if (ch == ';') { if (esc_n < 7) esc_n++; return; }
        esc_state = 0;
        if (g_trace) fprintf(stderr, "[esc %d;%d%c]%c", esc_p[0], esc_p[1], ch, 10);
        if (ch == 'H' || ch == 'f') {
            cur_r = (esc_p[0] ? esc_p[0] : 1) - 1; cur_c = (esc_n && esc_p[1] ? esc_p[1] : 1) - 1;
            if (cur_r >= ROWS) cur_r = ROWS - 1;
            if (cur_c >= COLS) cur_c = COLS - 1;
        } else if (ch == 'm') { for (int i = 0; i <= esc_n; i++) sgr(esc_p[i]); }
        else if (ch == 'J') { scroll(0, 0, ROWS - 1, COLS - 1, 0, 0x07); cur_r = cur_c = 0; }
        else if (ch == 's') { sv_r = cur_r; sv_c = cur_c; }
        else if (ch == 'u') { cur_r = sv_r; cur_c = sv_c; }
        else if (ch == 'K') for (int c = cur_c; c < COLS; c++) { scr[cur_r][c] = ' '; att[cur_r][c] = (uint8_t)cur_a; }
        else fprintf(stderr, "[dos] ESC[%c ignored\n", ch);
        dirty = 1;
        return;
    }
    switch (ch) {
    case 27: esc_state = 1; return;
    case '\r': cur_c = 0; return;
    case '\n': if (++cur_r >= ROWS) { cur_r = ROWS - 1; scroll(0, 0, ROWS - 1, COLS - 1, 1, 0x07); } return;
    case 8: if (cur_c) cur_c--; return;
    case 7: return;
    }
    if (cur_c >= COLS) { cur_c = 0; con_put('\n'); }
    scr[cur_r][cur_c] = ch; att[cur_r][cur_c] = (uint8_t)cur_a; used[cur_r] = 1; cur_c++;
    dirty = 1;
}

/* Repaint the whole screen on a VT terminal, before every wait for a key. */
static void repaint(void)
{
    if (!g_tty || !dirty) return;
    static const int vt[8] = {0, 4, 2, 6, 1, 5, 3, 7};          /* CGA -> ANSI colour */
    static char buf[ROWS * COLS * 16 + 64];
    int n = 0, last = -1;
    n += sprintf(buf + n, "\x1b[?25l");
    for (int r = 0; r < ROWS; r++) {
        n += sprintf(buf + n, "\x1b[%d;1H", r + 1);
        for (int c = 0; c < COLS; c++) {
            if (att[r][c] != last) {
                last = att[r][c];
                n += sprintf(buf + n, "\x1b[0;%d;%dm", 30 + vt[last & 7], 40 + vt[(last >> 4) & 7]);
            }
            buf[n++] = (char)scr[r][c];
        }
    }
    n += sprintf(buf + n, "\x1b[0m\x1b[%d;%dH\x1b[?25h", cur_r + 1, cur_c + 1);
    fwrite(buf, 1, n, stdout);
    fflush(stdout);
    dirty = 0;
}

/* ------------------------------------------------------------------- input */
static void finish(int code)
{
    for (int r = 1; r <= cur_r; r++) tx_line(r, r < cur_r);   /* what is still in the window; the prompt has no newline */
    if (g_trace)
        for (int r = 0; r < ROWS; r++) fprintf(stderr, "|%.80s|%c", (char *)scr[r], 10);
    if (g_tty) { repaint(); printf("\x1b[%d;1H\n", ROWS); }
    if (g_tx) fclose(g_tx);
    if (g_prn) fclose(g_prn);
    exit(code);
}

static int stdin_tty(void) { return isatty(fileno(stdin)); }

static int get_key(void)
{
    if (g_script) return ' ';          /* **MORE**, "strike any key" */
    repaint();
#ifdef _WIN32
    if (stdin_tty()) {
        int k = _getch();
        if (k == 0 || k == 0xE0) { _getch(); return 0; }
        if (k == 3) finish(0);           /* ctrl-C */
        return k;
    }
#endif
    int k = getchar();
    if (k == EOF) finish(0);
    return k == '\n' ? '\r' : k;
}

/* INT 21h/0Ah: up to max chars into buf, echoed on the screen, then CR. */
static int read_line(char *buf, int max)
{
    int n = 0;
    if (g_script || !stdin_tty()) {
        char line[512];
        repaint();
        if (!fgets(line, sizeof line, g_script ? g_script : stdin)) finish(0);
        line[strcspn(line, "\r\n")] = 0;
        for (; line[n] && n < max; n++) { buf[n] = line[n]; con_put((uint8_t)line[n]); }
    } else {
        for (;;) {
            int k = get_key();
            if (k == '\r' || k == '\n') break;
            if (k == 8 || k == 127) { if (n) { n--; con_put(8); con_put(' '); con_put(8); } continue; }
            if (k == 27) { while (n) { n--; con_put(8); con_put(' '); con_put(8); } continue; }
            if (k >= 32 && k < 127 && n < max) { buf[n++] = (char)k; con_put((uint8_t)k); }
        }
    }
    con_put('\r');
    return n;
}

/* ------------------------------------------------------------------- files */
static FILE *fh[32];

/* A DOS path (DATA\ZORK1.DAT, B:SAVE\ZORK1.DAT) inside the game folder. */
static void host_path(CPU *cpu, uint16_t off, char *out, size_t sz)
{
    char p[128];
    int i = 0;
    for (; i < 127; i++) {
        p[i] = (char)mem_read8(cpu, cpu->ds, (uint16_t)(off + i));
        if (!p[i] || p[i] == '\r') break;
        if (p[i] == '\\') p[i] = '/';
    }
    p[i] = 0;
    const char *s = p;
    if (s[0] && s[1] == ':') s += 2;
    while (*s == '/') s++;
    snprintf(out, sz, "%s/%s", g_game, s);
}

static void ok(CPU *cpu) { cpu->flags &= ~FLAG_CF; }
static void fail(CPU *cpu, uint16_t err) { cpu->flags |= FLAG_CF; cpu->ax = err; }

static int new_handle(FILE *f)
{
    for (int h = 5; h < 32; h++) if (!fh[h]) { fh[h] = f; return h; }
    fclose(f);
    return -1;
}

static void prn(uint8_t c)
{
    if (!g_prn) g_prn = fopen("zork1.prn", "ab");    /* SCRIPT: the printer */
    if (g_prn) fputc(c, g_prn);
}

/* --------------------------------------------------------------- services */
void dos_int21(CPU *cpu)
{
    char path[512];
    if (g_trace) fprintf(stderr, "[21 %02X dx=%04X]\n", cpu->ah, cpu->dx);
    switch (cpu->ah) {
    case 0x01: { int k = get_key(); con_put((uint8_t)k); cpu->al = (uint8_t)k; break; }
    case 0x02: con_put(cpu->dl); break;
    case 0x05: prn(cpu->dl); break;
    case 0x06:
        if (cpu->dl != 0xFF) { con_put(cpu->dl); break; }
        cpu->al = 0; cpu->flags |= FLAG_ZF;            /* no key waiting */
        break;
    case 0x07: case 0x08: cpu->al = (uint8_t)get_key(); break;
    case 0x09:
        for (uint16_t o = cpu->dx; ; o++) { uint8_t c = mem_read8(cpu, cpu->ds, o); if (c == '$') break; con_put(c); }
        break;
    case 0x0A: {
        uint16_t b = cpu->dx;
        int max = mem_read8(cpu, cpu->ds, b) - 1;
        char line[256];
        int n = read_line(line, max < 0 ? 0 : max);
        mem_write8(cpu, cpu->ds, (uint16_t)(b + 1), (uint8_t)n);
        for (int i = 0; i < n; i++) mem_write8(cpu, cpu->ds, (uint16_t)(b + 2 + i), (uint8_t)line[i]);
        mem_write8(cpu, cpu->ds, (uint16_t)(b + 2 + n), '\r');
        break;
    }
    case 0x0D: break;
    case 0x0E: cpu->al = 3; break;                     /* drives A: B: C: */
    case 0x19: cpu->al = 2; break;                     /* C: */
    case 0x2C:
        if (g_script) {                                /* deterministic: 12:00:00.00, +1/100 s per call */
            unsigned t = g_clock++;
            cpu->ch = (uint8_t)(12 + t / 360000); cpu->cl = (uint8_t)(t / 6000 % 60);
            cpu->dh = (uint8_t)(t / 100 % 60); cpu->dl = (uint8_t)(t % 100);
        } else {
            time_t now = time(NULL); struct tm *tm = localtime(&now);
            cpu->ch = (uint8_t)tm->tm_hour; cpu->cl = (uint8_t)tm->tm_min;
            cpu->dh = (uint8_t)tm->tm_sec; cpu->dl = (uint8_t)(clock() * 100 / CLOCKS_PER_SEC % 100);
        }
        break;
    case 0x30: cpu->ax = 0x1403; break;                /* DOS 3.20 */
    case 0x3C: case 0x3D: {
        host_path(cpu, cpu->dx, path, sizeof path);
        FILE *f = fopen(path, cpu->ah == 0x3C ? "w+b" : ((cpu->al & 3) ? "r+b" : "rb"));
        int h = f ? new_handle(f) : -1;
        if (h < 0) fail(cpu, 2); else { cpu->ax = (uint16_t)h; ok(cpu); }
        break;
    }
    case 0x3E:
        if (cpu->bx < 32 && fh[cpu->bx]) { fclose(fh[cpu->bx]); fh[cpu->bx] = NULL; ok(cpu); }
        else fail(cpu, 6);
        break;
    case 0x3F: case 0x40: {
        FILE *f = cpu->bx < 32 ? fh[cpu->bx] : NULL;
        if (!f) {
            if (cpu->ah == 0x40 && cpu->bx >= 1 && cpu->bx <= 2) {
                for (unsigned i = 0; i < cpu->cx; i++) con_put(mem_read8(cpu, cpu->ds, (uint16_t)(cpu->dx + i)));
                cpu->ax = cpu->cx; ok(cpu);
            } else fail(cpu, 6);
            break;
        }
        uint8_t *p = cpu->mem + seg_off(cpu->ds, cpu->dx);
        fseek(f, 0, SEEK_CUR);                         /* C stdio: between reads and writes */
        size_t n = cpu->ah == 0x3F ? fread(p, 1, cpu->cx, f) : fwrite(p, 1, cpu->cx, f);
        cpu->ax = (uint16_t)n; ok(cpu);
        break;
    }
    case 0x41: host_path(cpu, cpu->dx, path, sizeof path); if (remove(path)) fail(cpu, 2); else ok(cpu); break;
    case 0x42: {
        FILE *f = cpu->bx < 32 ? fh[cpu->bx] : NULL;
        if (!f) { fail(cpu, 6); break; }
        long pos = (long)((uint32_t)cpu->cx << 16 | cpu->dx);
        fseek(f, pos, cpu->al == 0 ? SEEK_SET : cpu->al == 1 ? SEEK_CUR : SEEK_END);
        pos = ftell(f);
        cpu->ax = (uint16_t)pos; cpu->dx = (uint16_t)(pos >> 16); ok(cpu);
        break;
    }
    case 0x4C: finish(cpu->al); break;
    default: fprintf(stderr, "[dos] int 21h ah=%02X unhandled\n", cpu->ah); fail(cpu, 1); break;
    }
}

void bios_int10(CPU *cpu)
{
    switch (cpu->ah) {
    case 0x06: if (g_trace) fprintf(stderr, "[scroll %d,%d-%d,%d n=%d cur=%d,%d]%c", cpu->ch, cpu->cl, cpu->dh, cpu->dl, cpu->al, cur_r, cur_c, 10);
        scroll(cpu->ch, cpu->cl, cpu->dh, cpu->dl, cpu->al, cpu->bh); break;
    case 0x0F: cpu->al = 3; cpu->ah = COLS; cpu->bh = 0; break;   /* 80x25 colour */
    default: fprintf(stderr, "[dos] int 10h ah=%02X unhandled\n", cpu->ah); break;
    }
}

void int_handler(CPU *cpu, unsigned num)
{
    if (num == 0x17) {                                 /* printer: always ready */
        if (cpu->ah == 0) prn(cpu->al);
        cpu->ah = 0x90;
        return;
    }
    fprintf(stderr, "[dos] int %02Xh unhandled\n", num);
}

void bios_int16(CPU *cpu) { (void)cpu; }
void mouse_int33(CPU *cpu) { (void)cpu; }
uint8_t port_in8(CPU *cpu, uint16_t port) { (void)cpu; (void)port; return 0xFF; }
uint16_t port_in16(CPU *cpu, uint16_t port) { (void)cpu; (void)port; return 0xFFFF; }
void port_out8(CPU *cpu, uint16_t port, uint8_t v) { (void)cpu; (void)port; (void)v; }
void port_out16(CPU *cpu, uint16_t port, uint16_t v) { (void)cpu; (void)port; (void)v; }
void recomp_div0(const char *what) { fprintf(stderr, "[dos] divide by zero (%s)\n", what); }

/* --------------------------------------------------------------- dispatch */
static void (*lookup(uint16_t cs, uint16_t off))(CPU *)
{
    if (cs != g_psp_seg) return NULL;
    unsigned lo = 0, hi = g_func_count;
    while (lo < hi) {
        unsigned m = (lo + hi) / 2;
        if (g_funcs[m].addr == off) return g_funcs[m].fn;
        if (g_funcs[m].addr < off) lo = m + 1; else hi = m;
    }
    return NULL;
}

static void miss(const char *how, uint16_t cs, uint16_t off)
{
    fprintf(stderr, "[dos] %s %04X:%04X: no lifted function there\n", how, cs, off);
    finish(3);
}

void recomp_dispatch(CPU *cpu, uint16_t seg, uint16_t off)
{
    if (off == 0xFFFF) return;
    void (*fn)(CPU *) = lookup(seg, off);
    if (fn) fn(cpu); else miss("jmp", seg, off);
}
void dispatch_near(CPU *cpu, uint16_t cs, uint16_t off)
{
    void (*fn)(CPU *) = lookup(cs, off);
    if (fn) fn(cpu); else miss("call", cs, off);
}
void dispatch_far(CPU *cpu, uint16_t cs, uint16_t off) { recomp_dispatch(cpu, cs, off); }

/* ------------------------------------------------------------------- boot */
int main(int argc, char **argv)
{
    for (int i = 1; i < argc; i++) {
        if (!strcmp(argv[i], "--game") && i + 1 < argc) g_game = argv[++i];
        else if (!strcmp(argv[i], "--script") && i + 1 < argc) {
            if (!(g_script = fopen(argv[++i], "r"))) { perror(argv[i]); return 1; }
        } else if (!strcmp(argv[i], "--transcript") && i + 1 < argc) {
            if (!(g_tx = fopen(argv[++i], "w"))) { perror(argv[i]); return 1; }
        } else { fprintf(stderr, "usage: %s [--game DIR] [--script FILE] [--transcript FILE]\n", argv[0]); return 2; }
    }
    g_trace = getenv("ZDOS_TRACE") != NULL;
    g_tty = !g_script && isatty(fileno(stdout));
#ifdef _WIN32
    if (g_tty) {
        HANDLE h = GetStdHandle(STD_OUTPUT_HANDLE); DWORD m;
        if (GetConsoleMode(h, &m)) SetConsoleMode(h, m | ENABLE_VIRTUAL_TERMINAL_PROCESSING);
        printf("\x1b[2J");
    }
#endif
    static CPU c;
    CPU *cpu = &c;
    cpu_init(cpu);
    cpu->mem = calloc(1, MEM_SIZE);
    for (int r = 0; r < ROWS; r++) for (int col = 0; col < COLS; col++) { scr[r][col] = ' '; att[r][col] = 0x07; }

    /* The interpreter looks for "COPR. IBM" (or "COMPAQ Co") in the ROM at
     * F800 and falls back to plain teletype output without it. Put it where a
     * real IBM BIOS has it. */
    memcpy(cpu->mem + 0xFE00E, "COPR. IBM 1981", 14);

    uint16_t psp = g_psp_seg;
    uint8_t *p = cpu->mem + psp * 16;
    p[0] = 0xCD; p[1] = 0x20;                          /* int 20h */
    p[2] = 0x00; p[3] = 0xA0;                          /* top of memory: A000 */
    p[0x80] = 0; p[0x81] = '\r';                       /* empty command tail */
    memcpy(p + 0x100, g_image, g_image_len);
    cpu->cs = cpu->ds = cpu->es = cpu->ss = psp;
    cpu->sp = 0xFFFE;
    push16(cpu, 0x0000);                               /* a .COM's ret goes to PSP:0000 */
    fn_0100(cpu);
    finish(0);
    return 0;
}
