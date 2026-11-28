# Zaxxon port kit (portable C99)

A small, dependency-free model of the Zaxxon main board that runs the original
ROMs.  Use it as-is on a microcontroller (ESP32, RP2040, STM32 ...) by adding a
display, input and sound back-end, or as the reference to test a native
rewrite against.  See [`../docs/PORTING.md`](../docs/PORTING.md).

| file | lines | what |
|---|---|---|
| `z80.c/h` | ~700 | Z80 interpreter |
| `zaxxon_machine.c/h` | ~210 | memory map, LS259 latches, coin latches, VBLANK IRQ, inputs, 8255 hook |
| `zaxxon_video.c/h` | ~250 | scanline renderer (background skew, sprites, characters, palette) |
| `pc_sim.c` | ~200 | headless PC harness: screenshots (PPM), scripted inputs, sound log, RAM watch, coverage |

## Build and run on a PC

```bash
cd port
make
./pc_sim ../roms 1800 150 /tmp/zx            # 30 s of attract mode, a screenshot every 150 frames
./pc_sim ../roms 2400 200 /tmp/zx "100:coin,160:start1,200:release,400:fire,402:release"
./pc_sim ../roms 600 0 /tmp/zx "" "6067,6407"   # log lives / ship state changes
```

Screenshots are 224 × 256 PPM files already rotated like the cabinet monitor;
`/tmp/zx_sound.log` lists every 8255 port change (frame, port, value).

## Minimal integration

```c
#include "zaxxon_machine.h"

static zaxxon_machine m;
static zaxxon_gfx g;
/* 68 KB of decoded graphics, read for every pixel: keep them in fast RAM */
static uint8_t chars[ZAXXON_CHARS_SIZE], tiles[ZAXXON_TILES_SIZE], sprites[ZAXXON_SPRITES_SIZE];

void setup(void) {
    g.chars = (uint8_t (*)[8][2])chars;
    g.tiles = (uint8_t (*)[8][4])tiles;
    g.sprites = (uint8_t (*)[32][16])sprites;
    zaxxon_gfx_decode(&g, rom_tx, rom_bg, rom_spr, rom_map, rom_prom);   /* map used in place */
    zaxxon_init(&m, rom_program);  /* 0x5000 bytes: rom3d + rom2d + rom1d */
    m.sound_write = my_sound_port_write;
}

void every_frame(void) {          /* 60 Hz */
    zaxxon_video_regs r;
    uint8_t line[256];
    m.sw00 = joystick_bits();      /* IN_RIGHT | IN_LEFT | IN_DOWN | IN_UP | IN_FIRE */
    m.sw100 = start_bits();        /* IN_START1 | IN_START2 */
    zaxxon_run_frame(&m);
    zaxxon_video_state(&m, &r);
    for (int y = ZAXXON_VISIBLE_Y0; y <= ZAXXON_VISIBLE_Y1; y++) {
        zaxxon_render_line(&g, &r, y, line);
        lcd_write_column(y - ZAXXON_VISIBLE_Y0, line, g.palette565);  /* rotated display */
    }
}
```

The ROM images are **not** part of this kit's code; load them from flash/SD or
convert your own dumps into C arrays (e.g. `xxd -i`).
