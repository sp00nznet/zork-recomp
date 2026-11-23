/* zrt - runtime for story files lifted to C by zrecomp (Z-machine V3).
 * Written from the Z-Machine Standards Document 1.1. MIT licensed. */
#ifndef ZRT_H
#define ZRT_H
#include <stdint.h>

typedef uint16_t zw;
typedef struct zroutine {
    uint32_t addr;                 /* byte address of the routine header */
    zw (*fn)(uint32_t resume);
    uint8_t nloc;
    zw def[15];                    /* V3 local defaults from the header */
} zroutine;

typedef struct zframe {
    const zroutine *r;
    uint32_t retpc;                /* pc in the caller after the call */
    int store, argc, base;         /* base: index of local 1 in zs[] */
} zframe;

extern uint8_t *zm;
extern zw zs[];
extern int zsp, zfp, znf;
extern zframe zfr[];

#define RB(a) (zm[(zw)(a)])
#define RW(a) ((zw)(zm[(zw)(a)] << 8 | zm[(zw)((a) + 1)]))
#define GV(n) RW(zglobals + 2 * (n))
#define SETG(n, v) zstorew((zw)(zglobals + 2 * (n)), (v))
#define PUSH(v) (zs[zsp++] = (zw)(v))
#define POP() (zs[--zsp])
extern zw zglobals;

zw zcall(const zroutine *r, uint32_t retpc, int store, const zw *av, int n);
zw zresume_child(void);
const zroutine *zlookup(zw packed);
void zbadresume(uint32_t pc);
zw zvar_get(zw n);
void zvar_set(zw n, zw v);
void zstorew(zw a, zw v);
void zstoreb(zw a, uint8_t v);
zw zdiv(zw a, zw b);
zw zmod(zw a, zw b);

zw zparent(zw o);
zw zsibling(zw o);
zw zchild(zw o);
int ztest_attr(zw o, zw a);
void zset_attr(zw o, zw a, int on);
void zinsert(zw o, zw d);
void zremove(zw o);
zw zget_prop(zw o, zw p);
zw zget_prop_addr(zw o, zw p);
zw zget_next_prop(zw o, zw p);
zw zget_prop_len(zw a);
void zput_prop(zw o, zw p, zw v);

void zputc(zw c);
void zprint_zstr(uint32_t addr);
void zprint_obj(zw o);
void zprint_num(int16_t n);
void zsread(zw text, zw parse);
void zstatus(void);
void zsplit(zw lines);
void zset_window(zw w);
void zoutput_stream(int16_t s, zw table);
zw zrandom(int16_t n);
int zverify(void);
zw zsave(uint32_t pc);
void zrestore(void);
void zrestart(void);
void zquit(void);

/* from the generated file */
extern const zroutine RT_MAIN;
extern const zroutine *const zroutines[];
extern const int zroutine_count;
extern const unsigned zstory_release, zstory_checksum;
extern const char zstory_serial[];
#endif
