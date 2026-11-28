/*
 * z80.h - small, portable Zilog Z80 interpreter (C99, no dependencies).
 *
 * Written for the Zaxxon port kit.  It implements every documented
 * instruction plus the common undocumented ones (IXH/IXL/IYH/IYL, SLL,
 * DDCB register copies, ED mirrors), IM 0/1/2, NMI, HALT and R.
 * Timing is per instruction (T-states), which is all a 1982 arcade board
 * needs.  Easy to drop into an ESP32 / RP2040 / STM32 project: provide the
 * four bus callbacks and call z80_run() once per video frame.
 */
#ifndef Z80_H
#define Z80_H

#include <stdint.h>

/* ZX_HOT marks the hot-path functions; an ESP32 build defines it as IRAM_ATTR */
#ifndef ZX_HOT
#define ZX_HOT
#endif

typedef struct z80 {
    uint8_t  a, f, b, c, d, e, h, l;          /* main registers      */
    uint8_t  a_, f_, b_, c_, d_, e_, h_, l_;  /* alternate registers */
    uint16_t ix, iy, sp, pc;
    uint8_t  i, r;
    uint8_t  iff1, iff2, im, halted;
    uint8_t  ei_delay;        /* EI enables interrupts after the next opcode */
    uint8_t  irq_line;        /* level triggered /INT input (1 = asserted)  */
    uint8_t  nmi_pending;     /* edge triggered /NMI                        */
    uint8_t  irq_vector;      /* data bus value in IM0/IM2 (0xFF = RST 38)  */

    void    *ctx;
    uint8_t (*read)(void *ctx, uint16_t addr);
    void    (*write)(void *ctx, uint16_t addr, uint8_t val);
    uint8_t (*in)(void *ctx, uint16_t port);
    void    (*out)(void *ctx, uint16_t port, uint8_t val);

    uint64_t cycles;          /* total T-states executed */
} z80;

void z80_reset(z80 *cpu);
/* execute one instruction (or accept an interrupt); returns T-states used */
int  z80_step(z80 *cpu);
/* run for at least 'cycles' T-states; returns the number really executed */
int  z80_run(z80 *cpu, int cycles);
void z80_nmi(z80 *cpu);
void z80_set_irq(z80 *cpu, int asserted);

#endif
