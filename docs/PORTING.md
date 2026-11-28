# Porting Zaxxon to other hardware (ESP32 and friends)

There are two ways to get Zaxxon onto new hardware.  This repository supports
both.

| | A. emulate the board | B. translate the program |
|---|---|---|
| what runs | the original Z80 code on a Z80 interpreter | your own C/C++ re-implementation of the game logic |
| effort | small – `port/` already works | large – ~7 700 Z80 instructions to translate |
| accuracy | exact (it *is* the original) | as good as your translation |
| CPU cost | Z80 interpreter (~3 MHz) + renderer | renderer only |
| freedom | must keep the original resolution / logic | change anything (resolution, controls, new levels) |
| needs | `port/*.c` | `disasm/zaxxon.asm`, `docs/*`, `port/zaxxon_video.c` |

Recommendation: **start with A** (you get a working, correct game in a day),
then, if you want, replace pieces of the Z80 code with native code one routine
at a time (B) while comparing RAM state against the emulated original.

---------------------------------------------------------------------------

## A. Board emulation with `port/`

`port/` contains a complete, platform-independent model of the board:

| file | what |
|---|---|
| `z80.c/h` | Z80 interpreter (documented + common undocumented opcodes, IM0/1/2, NMI) |
| `zaxxon_machine.c/h` | memory map, latches, coin logic, VBLANK interrupt, inputs |
| `zaxxon_video.c/h` | scanline renderer: background, sprites, characters, palette |
| `pc_sim.c` | headless PC harness: runs the ROMs, writes screenshots and a sound log |

It was validated by running the original ROMs: attract mode, the demo, coin /
start / play / game-over and the built-in test mode (all ROM checksums and RAM
tests pass) behave as on MAME — see `docs/img/`.

### A.1 Frame loop

```c
zaxxon_machine m;  zaxxon_gfx g;  zaxxon_video_regs r;  uint8_t line[256];

g.chars = ...; g.tiles = ...; g.sprites = ...;   // storage, see zaxxon_video.h
zaxxon_gfx_decode(&g, tx, bg, spr, map, prom);   // once (map is used in place)
zaxxon_init(&m, program_rom);                      // 0x5000 bytes

for (;;) {                                         // 60 times per second
    m.sw00  = read_joystick();                     // IN_RIGHT/LEFT/DOWN/UP/FIRE
    m.sw100 = read_start_buttons();                // IN_START1 / IN_START2
    if (coin_pressed()) zaxxon_insert_coin(&m, 0);
    zaxxon_run_frame(&m);                          // ~50 700 Z80 T-states
    zaxxon_video_state(&m, &r);
    for (int y = ZAXXON_VISIBLE_Y0; y <= ZAXXON_VISIBLE_Y1; y++) {
        zaxxon_render_line(&g, &r, y, line);       // 256 palette indices
        push_line_to_display(y, line, g.palette565);
    }
}
```

### A.2 Display

* The board makes 256 × 224 pixels, the cabinet monitor is turned 90°, so
  the game is **224 wide × 256 tall**.  One rendered line = one *column* of the
  portrait image (`pc_sim.c: screenshot()` shows the mapping).
* A 240 × 320 ILI9341 / ST7789 in portrait fits it 1:1 (8 px border left/right,
  32 px top/bottom).  Set the controller's MADCTL "row/column exchange" so that
  each rendered 256-pixel line can be streamed as one column – no frame buffer
  or rotation needed, just a 512-byte line buffer (RGB565) per DMA transfer.
* Bandwidth: 224 × 256 × 16 bit = 917 kbit per frame.  SPI at 40 MHz gives
  ~40 fps; for a solid 60 fps use the ESP32's 8-bit parallel (I80 / LCD_CAM on
  ESP32-S3) bus, or run the CPU at 60 Hz and refresh the display every 2nd
  frame (30 fps looks fine for Zaxxon).
* VGA: 256 × 224 maps to a 640 × 480 mode with 2× scaling (ESP32 "bitluni"
  / FabGL style); remember the rotation.

### A.3 CPU / memory budget (ESP32 @ 240 MHz)

* Z80 interpreter: measured ~5 100 Z80 instructions per frame (the CPU is
  fully busy: the main loop spins waiting for VBLANK) ≈ 0.31 M instr/s.  An
  interpreter like `z80.c` needs roughly 60-120 host cycles per Z80 instruction
  → 20-40 MHz of one 240 MHz core.  On a PC `pc_sim` runs ~100× real time.  Put it on core 1, the renderer + display DMA on
  core 0.  Compile with `-O2`, mark `z80_step`, `mem_read`, `mem_write` with
  `IRAM_ATTR`.
* RAM: `zaxxon_machine` ≈ 6 KB (the program ROM is read in place, so it can
  stay in flash), decoded graphics 68 KB
  (tiles and sprites 32 KB each, packed 2 pixels per byte, chars 4 KB packed 4
  per byte; the 32 KB bg map is read in place from the ROM).  The caller
  supplies each array (`zaxxon_gfx` holds pointers): keep tiles and chars in
  internal RAM (read for every pixel); the sprites can be pre-decoded into
  flash by `tools/make_rom_header.py`.  That is what this firmware (`src/`) does – it needs
  no PSRAM.
* Per-line render cost: 256 bg pixels (one table lookup each) + up to 32 sprites
  + 256 fg pixels.  ~1-2 µs per pixel budget is plenty.

### A.4 Inputs

`sw00` bits: `IN_RIGHT 0x01, IN_LEFT 0x02, IN_DOWN 0x04, IN_UP 0x08,
IN_FIRE 0x10` (active high).  "Down" pulls the plane up (aircraft style
controls), as on the arcade.  `sw01` is player 2 for cocktail cabinets only
(bits 2/3 are swapped: 0x04 = up, 0x08 = down).  `zaxxon_insert_coin(&m, 0/1)`
for coin A/B, `zaxxon_service_switch()` enters the test mode.  Dip switches:
`m.dsw02` / `m.dsw03` (defaults 0x7F / 0x33 = 3 lives, bonus 10000, 1C/1C, sound
on, upright).

### A.5 Sound

The real board has no sound CPU: the 8255 outputs switch analog circuits on and
off.  Set `m.sound_write` to get every port write (port 0 = A, 1 = B, 2 = C,
3 = control) and implement the table in `HARDWARE.md §6`:

* "loop while 0" bits: start a looping sample when the bit goes 1→0, stop on 0→1.
* one-shot bits: play once on the 1→0 edge.
* port A bits 0-1 set the engine volume (MAME: 0.5 + 0.157 × value).

On an ESP32 use I2S (internal DAC on the original ESP32, or an I2S DAC such
as MAX98357A) and mix up to ~8 voices of 8-bit 22 kHz PCM.  The sample set is
not included here (MAME's `zaxxon.zip` sample pack, or record/synthesize your
own).

### A.6 High scores

MAME's hiscore plugin saves RAM 6100-617D (the high score table, 0x7E bytes)
and 6038-603A (the top score).  Write those to NVS/EEPROM when a game ends
(`main_mode` goes from 3 to 1) and restore them after `mode0_power_on` has run
(i.e. once `main_mode` (6005) becomes 1).

---------------------------------------------------------------------------

## B. Translating the program to native code

`disasm/zaxxon.asm` re-assembles to the exact original ROMs, so you can also
modify the game at the assembly level and run it in `port/` (or MAME) to test.
For a native rewrite:

1. **Keep the hardware model** – `zaxxon_video.c` renders from the same
   video RAM / sprite RAM / scroll register the game writes, so your C game
   logic only has to produce those (or you can draw with your own renderer).
2. **Keep the frame structure** – call your `game_frame()` once per VBLANK,
   exactly as `irq_vblank` does; run the task queue (text/score) after it.
3. Translate in this order: helpers (`rst*`, `queue_task`, `print_string`,
   score BCD), state machines (`mode*`, `game_s*`), then the object handlers
   listed in `PROGRAM.md §6` one by one.
4. Validate every translated routine against the original: run both
   `port/` (original code) and your code from the same RAM snapshot for one
   frame and compare RAM 6000-6FFF, VRAM and sprite RAM.  `pc_sim` already
   has the hooks you need (`-DCOVERAGE`, the RAM watch argument).
5. Data you can take directly from the ROM: strings (`tbl_03bb`), score
   table (02FD), section list (08DA), coinage (0650), demo inputs (around
   3FFE), object/hit-box tables (1863-1906, ...), the whole background map
   (graphics ROMs).

Z80 idioms to watch for when translating:

* `rst 0x08/0x10/0x18/0x20` return from the **caller** – translate as an early
  `return` at the call site.
* `rst 0x28` + table = `switch (A)`.
* `ld hl,label / push hl / ... rst 0x28` = "after the switch, continue at label".
* `exx` swaps BC/DE/HL with the alternate set – the object code keeps a
  second pointer/position in the alternate registers (`obj_load_pos`).
* Scores and credits are packed BCD (`daa`).
* Screen addresses: VRAM offset = 32·X + Y in the unrotated frame; strings
  step by −32.

## Checking your port

```
cd port && make && ./pc_sim .. 1800 150 /tmp/shot
```

compare your screens with `docs/img/*.png` and your sound events with the
`/tmp/shot_sound.log` produced by the reference.
