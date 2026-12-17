# Port of ZAXXON for the TTGO-VGA32 board

Firmware that runs the original Zaxxon (Sega, 1982) ROMs on a LilyGO / TTGO
VGA32 board (ESP32): VGA output, PS/2 keyboard, sound, ROMs compiled into
flash.  60 fps, no tearing.  It runs standalone, or as an app loaded from an
SD card by [ESP32_Bootloader](https://github.com/ESP-WORKS/ESP32_Bootloader).

## Screenshots

Frames from the port's own board model and renderer (`port/pc_sim`), the same
code the firmware runs.  Zaxxon is rotated like the cabinet monitor and shown
1:1 (224×256) in the middle of the 400×300 VGA picture.

| | | |
|:-:|:-:|:-:|
| ![Attract screen](docs/images/screen1.png) | ![Fortress, first stage](docs/images/screen2.png) | ![Gun turrets and fuel](docs/images/screen3.png) |
| Attract: insert coin, high scores | Fortress wall, altitude gauge | Gun turret and missile |
| ![Explosion](docs/images/screen4.png) | ![Fortress floor](docs/images/screen5.png) | ![Space stage](docs/images/screen6.png) |
| Explosion | Fortress floor: fuel tanks, turrets | Enemy planes bursting |

Tested on a v1.4 board (ESP32-PICO-D4 rev 1.1).  PSRAM is **not** used: the
program ROM, the bg map and the pre-decoded sprites are read from flash. The
packed tiles and characters (36 KB) and two frame buffers live in internal RAM.
Not using PSRAM also avoids the PSRAM cache workaround that early ESP32s need,
which made the renderer about 25% slower.

## Layout

| path | contents |
|---|---|
| `platformio.ini` | the PlatformIO project (env `ttgo-vga32`, FabGL) |
| `src/main.cpp` | the firmware: VGA, PS/2 keyboard, sound mixer, the two-core frame loop |
| `src/port_*.c` | build `port/*.c` with the hot functions in IRAM (`ZX_HOT`) |
| `src/zaxxon_roms.h`, `src/zaxxon_samples.h` | declarations of the ROM and sample arrays |
| `src/zaxxon_roms.c`, `src/zaxxon_samples.c` | **generated** from `roms/` by `tools/`, not committed |
| `port/` | the portable C99 port kit: Z80 core, board model, scanline renderer, plus the `pc_sim` PC harness |
| `tools/make_rom_header.py` | ROM dumps → `src/zaxxon_roms.c` (also pre-decodes the sprites) |
| `tools/make_sound_header.py` | MAME sample WAVs → `src/zaxxon_samples.c` (8-bit, 16 kHz) |
| `tools/pio_dist.py` | post-build step: packages the firmware into `dist/` |
| `partitions_sdboot.csv` | ESP32_Bootloader's partition layout, for env `ttgo-vga32-sdboot` |
| `dist/` | **generated** firmware packages (ROMs inside), not committed |
| `roms/` | your ROM dumps and sample WAVs, not committed |
| `docs/` | hardware, program and porting notes copied from the disassembly repo |

## Requirements

* PlatformIO (it fetches `espressif32@6.4.0` and FabGL itself)
* Python 3 (standard library only)
* a C99 compiler and `make` for the PC harness (optional)
* a TTGO VGA32 v1.4, a VGA monitor, a PS/2 keyboard, and speakers on the audio jack

### ROMs and samples

The ROMs and sound samples are © Sega and are **not** distributed.  Put them
in `roms/`, directly in the folder (not in a subfolder or a zip).

## Expected files in `roms/`

All 29 files are required.  The names must match exactly, lower case.

### ROMs: MAME set `zaxxon` ("set 1, rev D"), 17 files

`tools/make_rom_header.py` checks every size and stops if a file is missing or
the wrong size.

| file | size (bytes) | contents |
|---|---|---|
| `zaxxon_rom3d.u27` | 8192 | Z80 program |
| `zaxxon_rom2d.u28` | 8192 | Z80 program |
| `zaxxon_rom1d.u29` | 4096 | Z80 program |
| `zaxxon_rom14.u68` | 2048 | characters (text layer) |
| `zaxxon_rom15.u69` | 2048 | characters (text layer) |
| `zaxxon_rom6.u113` | 8192 | background tiles |
| `zaxxon_rom5.u112` | 8192 | background tiles |
| `zaxxon_rom4.u111` | 8192 | background tiles |
| `zaxxon_rom11.u77` | 8192 | sprites |
| `zaxxon_rom12.u78` | 8192 | sprites |
| `zaxxon_rom13.u79` | 8192 | sprites |
| `zaxxon_rom7.u90` | 8192 | background map |
| `zaxxon_rom8.u91` | 8192 | background map |
| `zaxxon_rom9.u92` | 8192 | background map |
| `zaxxon_rom10.u93` | 8192 | background map |
| `mro16.u76` | 256 | colour PROM |
| `zaxxon.u72` | 256 | colour PROM |

### Sound samples: MAME sample set `samples/zaxxon.zip`, 12 files

The WAVs are needed too: the firmware has no build without sound.  Any sample
rate, mono or stereo, 8- or 16-bit PCM.  `tools/make_sound_header.py` converts
them to 8-bit 16 kHz mono.

| file | sound |
|---|---|
| `00.wav` | battleship |
| `01.wav` | laser / force field |
| `02.wav` | base missile |
| `03.wav` | homing missile |
| `04.wav` | ship D (asteroid) |
| `05.wav` | ship C (background) |
| `08.wav` | cannon |
| `10.wav` | M-explosion |
| `11.wav` | S-explosion |
| `20.wav` | alarm 3 |
| `21.wav` | alarm 2 |
| `23.wav` | shot |

## Build and flash

### 1. Install PlatformIO

Install the PlatformIO Core CLI (`pip install platformio`, or the VS Code
extension, which installs it too).  If `pio` is not on your `PATH`, use the
copy in PlatformIO's own environment: `~/.platformio/penv/bin/pio`.  The first
build downloads the `espressif32@6.4.0` toolchain and FabGL, which takes a few
minutes.

### 2. Generate the ROM and sample sources

Put the ROMs and WAVs in `roms/` (see above), then:

```bash
python3 tools/make_rom_header.py     # roms/ -> src/zaxxon_roms.c
python3 tools/make_sound_header.py   # roms/*.wav -> src/zaxxon_samples.c
```

You only have to do this once, and again if the files in `roms/` change.  Both
tools take `[indir] [out.c]` arguments if your files are elsewhere.  The build
fails if either generated file is missing.

### 3. Build

Pick the build for how the board boots (details in
[Firmware options](#firmware-options) below):

```bash
pio run                              # standalone (env ttgo-vga32, the default)
pio run -e ttgo-vga32-sdboot         # app for ESP32_Bootloader (SD card)
```

| build | result |
|---|---|
| standalone | `dist/standalone/zaxxon-ttgo-vga32.bin`: one image, flash it at 0x0 |
| ESP32_Bootloader | `dist/sdcard/ZAXXON/` (`firmware.bin` + `version.txt`): copy the folder to the SD card root |

The raw app binary of each env is in `.pio/build/<env>/firmware.bin` (about
680 KB).

### 4. Flash and watch the serial log

Connect the board over USB, then:

```bash
pio run -t upload                    # builds if needed, then flashes
pio device monitor                   # 115200 baud: free memory and fps every 5 s
```

PlatformIO finds the serial port by itself.  If you have more than one, name it
with `--upload-port /dev/ttyACM0` (or `/dev/ttyUSB0`, `COM3`, ...).  On Linux
your user needs to be in the `dialout` group (or `uucp` on Arch) to open the
port.  `pio run -t clean` removes the build output.

### Firmware options

There are two PlatformIO envs.  Each build also writes a ready-to-use package
to `dist/`.  `dist/` has the ROMs compiled in (© Sega): it is in `.gitignore`,
don't commit or publish it.

| env | for | output |
|---|---|---|
| `ttgo-vga32` (default) | standalone: Zaxxon is the only firmware on the board | `dist/standalone/zaxxon-ttgo-vga32.bin` |
| `ttgo-vga32-sdboot` | an app loaded from the SD card by [ESP32_Bootloader](https://github.com/ESP-WORKS/ESP32_Bootloader) | `dist/sdcard/ZAXXON/firmware.bin` + `version.txt` |

**Standalone.**  `pio run -t upload` flashes it over USB as in step 4.  The
`dist/` image is one merged file (bootloader, partition table, app) for
flashing at offset **0x0** with any other tool, without PlatformIO:

```bash
esptool.py --chip esp32 --port /dev/ttyACM0 write_flash 0x0 dist/standalone/zaxxon-ttgo-vga32.bin
```

or with a browser flasher such as the ESP Web Flasher (address 0x0).  This
replaces anything on the board, ESP32_Bootloader included.

**ESP32_Bootloader.**  Install the bootloader on the board first (see its
README).  Then:

```bash
pio run -e ttgo-vga32-sdboot
```

and copy the `dist/sdcard/ZAXXON` folder to the root of the SD card.  `ZAXXON`
is the name the bootloader shows in its menu, so you can rename it.  For a
card with only Zaxxon on it, copy the two files to the card root instead: the
bootloader then skips its menu.  This env:

* uses the bootloader's partition layout (`partitions_sdboot.csv`).  The
  bootloader copies the app into its 2816 KB `ota_0` partition.
* builds with `-DZX_SDBOOT=1`, which erases `otadata` at the start of
  `setup()`, so the next power-up starts the bootloader again.  Without it the
  board would stay in Zaxxon.
* writes `version.txt` as `Zaxxon_<git commit>`.  The bootloader reflashes
  the app only when this changes.  A build with uncommitted changes gets a
  timestamp added, so it is always reflashed.
* refuses `-t upload`: flashing it over USB would overwrite the bootloader.

## Keys (PS/2 keyboard on the board's keyboard socket)

| key | action |
|---|---|
| arrows | move the ship (as the arcade stick: **down = climb**, up = dive) |
| SPACE | fire |
| 5 or C | insert coin |
| 1 / 2 | 1 / 2 player start |
| F2 | service switch (test mode) |
| F3 | reset |

Add `-DZX_INVERT_Y=1` to `build_flags` to make "up" climb.

## How it works

* VGA 400×300 @ 60.3 Hz (800×600 timing, every line sent twice), 64 colours (the
  board's RGB222 DAC).  The game picture is rotated like the cabinet monitor and
  shown 1:1 (224×256) in the middle.  Zaxxon's palette has 42 distinct colours,
  and about 33 of them stay distinct in RGB222.
* FabGL's `VGADirectController`: there is no VGA framebuffer.  An interrupt
  fills each pair of scanlines from one of two 224×256 frame buffers just
  before it is sent.  The buffers are swapped at vsync, so a half drawn frame
  is never shown.
* Every vsync, core 1 hands the frame it finished to the renderer and runs the
  next one (`zaxxon_run_frame`, ~7-9 ms).  Core 0 draws it with
  `zaxxon_render_line` (~6-15 ms) for the next vsync.  If drawing ever takes
  longer, a frame is skipped on screen but the game keeps full speed.
* Hot functions of the port kit go into IRAM through the `ZX_HOT` macro
  (`src/port_*.c`).
* Sound: the real board has analog sound circuits switched by the 8255.  The
  firmware replays MAME's Zaxxon sample set (12 WAVs, converted to 8-bit 16 kHz,
  176 KB of flash) with the same start/stop rules as MAME's `zaxxon_a.cpp`,
  mixed into the DAC on GPIO 25 (the board's audio jack).  The attract demo is
  silent, as on the arcade.  Sound starts with the coin click.

## Testing on a PC

`port/pc_sim` runs the same board model headless, which is the quickest way to
check a change to `port/` before flashing:

```bash
cd port
make
./pc_sim ../roms 1800 150 /tmp/zx      # 30 s of attract, a PPM screenshot every 150 frames
./pc_sim ../roms 2400 200 /tmp/zx "100:coin,160:start1,200:release,400:fire,402:release"
```

See `port/README.md` for the script and RAM-watch options.

## Troubleshooting

* The serial monitor prints the game and screen frame rates and the time per
  frame every 5 s.  Both should be about 60.
* "no internal RAM for ...": something else took internal RAM.  The message is
  followed by a map of the free memory.
* Picture cut off: the monitor doesn't like the mode.  `VGA_400x300_60Hz` is the
  standard 800×600 timing.  Other FabGL modes are listed in `fabglconf.h`.

## Credits

* **Zaxxon** © 1982 Sega.  The ROMs and samples are not part of this project.
* **[MAME](https://www.mamedev.org/)**: the Zaxxon driver documents the board,
  the sound start/stop rules here follow its `zaxxon_a.cpp`, and the sound
  samples come from its Zaxxon sample set.
* **[reyco2000](https://github.com/reyco2000)**: disassembly and annotation of
  the Zaxxon ROMs, which the board model and docs are based on.
* **[FabGL](https://github.com/fdivitto/FabGL)** by Fabrizio Di Vittorio: VGA
  output and the PS/2 keyboard driver.
* **[Claude Code](https://claude.com/claude-code)**: vibe coded using Claude
  Opus 5.5.
