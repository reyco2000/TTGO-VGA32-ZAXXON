/*
 * zaxxon_machine.c - Zaxxon main board.  See zaxxon_machine.h
 */
#include "zaxxon_machine.h"
#include <string.h>

ZX_HOT static uint8_t mem_read(void *ctx, uint16_t a)
{
    zaxxon_machine *m = (zaxxon_machine *)ctx;
    switch (a >> 13) {
    case 0: case 1: case 2:                    /* 0000-5FFF */
        return a < 0x5000 ? m->rom[a] : 0xff;  /* 5000-5FFF unpopulated */
    case 3:                                    /* 6000-7FFF */
        return a < 0x7000 ? m->ram[a & 0x0fff] : 0xff;
    case 4:                                    /* 8000-9FFF */
        return m->videoram[a & 0x03ff];
    case 5:                                    /* A000-BFFF */
        return m->spriteram[a & 0x00ff];
    case 6:                                    /* C000-DFFF inputs */
        if (a & 0x0600) return 0xff;
        if (a & 0x0100)
            return (uint8_t)((m->sw100 & 0x1f) | (m->coin_status[0] << 5) |
                             (m->coin_status[1] << 6) | (m->coin_status[2] << 7));
        switch (a & 3) {
        case 0: return m->sw00;
        case 1: return m->sw01;
        case 2: return m->dsw02;
        default: return m->dsw03;
        }
    default:                                   /* E000-FFFF */
        if ((a & 0xfc) == 0x3c) return m->ppi[a & 3];
        return 0xff;
    }
}

ZX_HOT static void latch1_write(zaxxon_machine *m, int bit, int v)
{
    if (v) m->latch1 |= (uint8_t)(1 << bit);
    else   m->latch1 &= (uint8_t)~(1 << bit);
    /* coin inputs are latched until the game clears them through COIN EN */
    if (bit < 3 && !v) m->coin_status[bit] = 0;
}

ZX_HOT static void latch2_write(zaxxon_machine *m, int bit, int v)
{
    if (v) m->latch2 |= (uint8_t)(1 << bit);
    else   m->latch2 &= (uint8_t)~(1 << bit);
    if (bit == 0 && !v) z80_set_irq(&m->cpu, 0);   /* INTON = 0 acknowledges */
}

ZX_HOT static void mem_write(void *ctx, uint16_t a, uint8_t v)
{
    zaxxon_machine *m = (zaxxon_machine *)ctx;
    switch (a >> 13) {
    case 3:
        if (a < 0x7000) m->ram[a & 0x0fff] = v;
        break;
    case 4:
        m->videoram[a & 0x03ff] = v;
        break;
    case 5:
        m->spriteram[a & 0x00ff] = v;
        break;
    case 6:
        if ((a & 0x0700) == 0) latch1_write(m, a & 7, v & 1);
        break;
    case 7: {
        int lo = a & 0xff;
        if ((lo & 0xfc) == 0x3c) {                 /* 8255 */
            m->ppi[lo & 3] = v;
            if (m->sound_write) m->sound_write(m->sound_user, lo & 3, v);
        } else if ((lo & 0xf4) == 0xf0) {          /* E0F0-E0F3 / E0F8-E0FB */
            int a3 = (lo >> 3) & 1;
            latch2_write(m, (a3 ? 4 : 0) | (lo & 3), v & 1);
            if (a3 && !(lo & 2)) {
                if (lo & 1) m->bg_position = (uint16_t)((m->bg_position & 0x0ff) | ((v << 8) & 0x700));
                else        m->bg_position = (uint16_t)((m->bg_position & 0x700) | v);
            }
        }
        break;
    }
    default:
        break;                                     /* ROM */
    }
}

void zaxxon_init(zaxxon_machine *m, const uint8_t *rom)
{
    memset(m, 0, sizeof(*m));
    m->rom = rom;
    m->dsw02 = 0x7f;   /* 10000 bonus, 3 lives, sound on, upright (MAME defaults) */
    m->dsw03 = 0x33;   /* 1 coin 1 credit */
    m->cpu.ctx = m;
    m->cpu.read = mem_read;
    m->cpu.write = mem_write;
    zaxxon_reset(m);
}

void zaxxon_reset(zaxxon_machine *m)
{
    m->latch1 = m->latch2 = 0;
    m->bg_position = 0;
    memset(m->coin_status, 0, sizeof(m->coin_status));
    z80_reset(&m->cpu);
}

void zaxxon_run_frame(zaxxon_machine *m)
{
    /* VBLANK starts at line 240 of 264: run the visible part, then raise
       the interrupt (only if INTON is set), then the blanking part.     */
    z80_run(&m->cpu, ZAXXON_CYCLES_FRAME * 240 / 264);
    if (m->latch2 & 1) z80_set_irq(&m->cpu, 1);
    z80_run(&m->cpu, ZAXXON_CYCLES_FRAME * 24 / 264);
}

void zaxxon_insert_coin(zaxxon_machine *m, int slot)
{
    if (slot >= 0 && slot < 3 && (m->latch1 >> slot & 1))
        m->coin_status[slot] = 1;
}

void zaxxon_service_switch(zaxxon_machine *m)
{
    z80_nmi(&m->cpu);
}

void zaxxon_video_state(const zaxxon_machine *m, zaxxon_video_regs *r)
{
    r->videoram = m->videoram;
    r->spriteram = m->spriteram;
    r->bg_position = m->bg_position;
    r->fg_color = (m->latch2 >> 1) & 1;
    r->bg_color = (m->latch2 >> 6) & 1;
    r->bg_enable = (m->latch2 >> 7) & 1;
    r->flip = !((m->latch1 >> 6) & 1);
}
