# CLAUDE.md

Zaxxon arcade ROMs running on a LilyGO / TTGO VGA32 v1.4 (ESP32-PICO-D4, no
PSRAM used) through a portable C model of the board.  See README.md for the
user-facing details.

## Origin

Split out on 2026-11-27 from `~/proyectos/zaxxon_disassemble` (its `esp32/`
VGA build, `port/`, and two scripts from `tools/`).  That repo still has the
annotated disassembly (`disasm/zaxxon.asm`), the graphics extractor, the
symbol database, the CoCo 3 port (`cocoport/`) and the NTSC composite ESP32
build (`esp32/`, env `esp32-composite`).  Look there for Z80 code questions.
`port/` is a **copy**: a fix to the board model here should usually be made
there too (cocoport's differential tests use that copy).

## Commands

```bash
python3 tools/make_rom_header.py      # roms/ -> src/zaxxon_roms.c   (needed before the first build)
python3 tools/make_sound_header.py    # roms/*.wav -> src/zaxxon_samples.c
pio run                               # build  (pio = ~/.platformio/penv/bin/pio if not on PATH)
pio run -t upload && pio device monitor
cd port && make && ./pc_sim ../roms 1800 150 /tmp/zx    # headless PC run, PPM screenshots
```

There is no unit-test suite.  To check a change: `pio run` must build, and for
changes in `port/` run `pc_sim` and look at the screenshots (`/tmp/zx_*.ppm`,
224×256, already rotated) and the sound log `/tmp/zx_sound.log`.  The serial
monitor on hardware prints game/screen fps and per-frame times every 5 s.
Both fps should stay at ~60.

## Layout

* `src/main.cpp`: all board-specific code: FabGL `VGADirectController`
  (400×300 @ 60.3 Hz, RGB222), PS/2 keyboard, sample mixer on the GPIO 25 DAC,
  and the frame loop (core 1 emulates, core 0 renders into the hidden one of
  two 224×256 buffers, swapped at vsync).
* `src/port_*.c`: `#include "../port/*.c"` with `ZX_HOT` = `IRAM_ATTR`.  Do not
  add `port/*.c` to the build another way or they are compiled twice.
* `port/`: C99 Z80 core (`z80.c`), board model (`zaxxon_machine.c`: memory map,
  latches, IRQ, inputs, 8255 sound hook), scanline renderer (`zaxxon_video.c`),
  PC harness (`pc_sim.c`).  Platform-independent; keep it that way (no ESP32
  headers, hot functions marked `ZX_HOT`).
* `tools/`: ROM / sample converters.  Defaults: input `roms/`, output `src/`.
* `docs/`: HARDWARE.md (memory map, video, sound bits, timing), PROGRAM.md (how
  the game program works), PORTING.md.  Reference copies from the parent repo.

## Rules

* ROMs, WAVs and the generated `src/zaxxon_roms.c` / `src/zaxxon_samples.c`
  are © Sega: never commit them (they are in `.gitignore`).
* Internal RAM is the constraint (no PSRAM).  The ROM, bg map and pre-decoded
  sprites stay in flash, tiles/chars and the frame buffers in internal RAM.
  Check the serial log's free-memory print after a change that allocates.
* The renderer is the time-critical part: ~6-15 ms of the 16.6 ms frame on
  core 0.  Measure (serial fps output) before and after a speed change.
* Arcade stick convention: down = climb.  `-DZX_INVERT_Y=1` flips it.
