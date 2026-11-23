/* What work/dos/gen/interp.c (tools/liftcom.py) compiles against: pcrecomp's
 * 16-bit CPU model plus the services src/dos/dos.c provides. */
#pragma once
#include "recomp16/cpu.h"

void dos_int21(CPU *cpu);
void bios_int10(CPU *cpu);
void bios_int16(CPU *cpu);
void mouse_int33(CPU *cpu);
void int_handler(CPU *cpu, unsigned num);
void recomp_div0(const char *what);
uint8_t  port_in8(CPU *cpu, uint16_t port);
uint16_t port_in16(CPU *cpu, uint16_t port);
void     port_out8(CPU *cpu, uint16_t port, uint8_t v);
void     port_out16(CPU *cpu, uint16_t port, uint16_t v);
void recomp_dispatch(CPU *cpu, uint16_t seg, uint16_t off);   /* jmp: no frame */
void dispatch_near(CPU *cpu, uint16_t cs, uint16_t off);      /* call: frame pushed */
void dispatch_far(CPU *cpu, uint16_t cs, uint16_t off);

#define SEG_0100 0x0100
typedef struct { uint32_t addr; void (*fn)(CPU *); } RecompFunc;
extern const RecompFunc g_funcs[];
extern const unsigned g_func_count;
extern const uint16_t g_psp_seg;
extern const unsigned g_image_len;
extern const uint8_t g_image[];
void fn_0100(CPU *cpu);
