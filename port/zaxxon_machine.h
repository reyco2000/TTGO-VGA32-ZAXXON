/*
 * zaxxon_machine.h - the Zaxxon main board (CPU, memory map, latches,
 * inputs, interrupts) around the z80 core.  Platform independent: the host
 * supplies the ROM images, sets the input bytes and reads the video/sound
 * state after each frame.
 *
 * Memory map (from MAME zaxxon.cpp, "derived from schematics"):
 *   0000-5FFF  ROM (0000-4FFF used)
 *   6000-6FFF  RAM 4K (stack at 6C00 downwards)
 *   8000-83FF  video RAM          (mirror 8000-9FFF)
 *   A000-A0FF  sprite RAM         (mirror A000-BFFF)
 *   C000-C003  read  SW00 SW01 DSW02 DSW03   (mirror mask 18FC)
 *   C100       read  SW100: start buttons + coin latches (mirror 18FF)
 *   C000-C007  write LS259 latch U55: coin enables/counters, flip (mirror 18F8)
 *   E03C-E03F  8255 PPI -> sound board                    (mirror 1F00)
 *   E0F0-E0F3  LS259 latch U56 q0-q3: INTON, FG colour       (mirror 1F00)
 *   E0F8-E0FB  U56 q4-q7 + bg position lo/hi, BG colour, BG enable
 *   The game uses the mirrors FF3C-FF3F and FFF0-FFFB.
 */
#ifndef ZAXXON_MACHINE_H
#define ZAXXON_MACHINE_H

#include <stdint.h>
#include "z80.h"
#include "zaxxon_video.h"

#define ZAXXON_CPU_HZ        3041250      /* 48.66 MHz / 16 */
#define ZAXXON_FPS           60           /* 6.0825 MHz / (384 * 264) = 60.0 Hz */
#define ZAXXON_CYCLES_FRAME  (ZAXXON_CPU_HZ / ZAXXON_FPS)

/* SW00 / SW01 bits (active high) */
#define IN_RIGHT   0x01
#define IN_LEFT    0x02
#define IN_DOWN    0x04     /* P1 joystick: pull back = climb on the monitor */
#define IN_UP      0x08
#define IN_FIRE    0x10
/* SW100 bits */
#define IN_START1  0x04
#define IN_START2  0x08

typedef struct zaxxon_machine {
    z80      cpu;
    const uint8_t *rom;        /* program ROM, 0x5000 bytes, used in place (can be in flash) */
    uint8_t  ram[0x1000];
    uint8_t  videoram[0x400];
    uint8_t  spriteram[0x100];

    uint8_t  latch1;           /* U55 outputs q0..q7 */
    uint8_t  latch2;           /* U56 outputs q0..q7 */
    uint16_t bg_position;
    uint8_t  ppi[4];           /* last values written to the 8255 */
    uint8_t  coin_status[3];   /* latched coin A, coin B, service coin */

    /* inputs set by the host */
    uint8_t  sw00, sw01;       /* joysticks */
    uint8_t  sw100;            /* start buttons (IN_START1/2) */
    uint8_t  dsw02, dsw03;     /* dip switches */

    /* host callback for sound: called on every 8255 port write */
    void   (*sound_write)(void *user, int port, uint8_t value);
    void    *sound_user;
} zaxxon_machine;

/* rom: 0x5000 bytes = rom3d.u27 + rom2d.u28 + rom1d.u29; not copied, must stay valid */
void zaxxon_init(zaxxon_machine *m, const uint8_t *rom);
void zaxxon_reset(zaxxon_machine *m);
/* run one video frame: CPU for a frame worth of cycles, then VBLANK irq */
void zaxxon_run_frame(zaxxon_machine *m);
void zaxxon_insert_coin(zaxxon_machine *m, int slot);   /* 0 = A, 1 = B, 2 = service */
void zaxxon_service_switch(zaxxon_machine *m);          /* NMI -> test mode */
/* video register snapshot for zaxxon_render_line() */
void zaxxon_video_state(const zaxxon_machine *m, zaxxon_video_regs *r);

#endif
