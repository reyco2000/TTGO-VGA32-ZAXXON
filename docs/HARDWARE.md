# Zaxxon hardware reference (for porting)

Everything here is taken from MAME's `src/mame/sega/zaxxon.cpp`, `zaxxon_v.cpp`
and `zaxxon_a.cpp` (which are derived from the Sega schematics) and was checked
against the program code in `disasm/zaxxon.asm`.  The C reference
implementation of all of it is in [`port/`](../port) and runs the original ROMs.

## 1. Board summary

| item | value |
|---|---|
| CPU | Z80 @ 48.66 MHz / 16 = **3.041 MHz** |
| Video | pixel clock 48.66/8 = 6.0825 MHz, HTOTAL 384, VTOTAL 264 → **60.0 Hz** |
| Visible area | 256 × 224 (lines 16–239), monitor rotated 90° (MAME `ROT90`) → **224 × 256 portrait** |
| Interrupts | VBLANK → /INT (IM 1, RST 38h) gated by the INTON latch; service switch → /NMI |
| Sound | 8255 PPI driving **discrete analog** circuits (no sound CPU); MAME uses samples |
| ROM | 20 KB program, 4 KB chars, 24 KB bg tiles, 24 KB sprites, 32 KB bg map, 2 × 256 B PROM |
| RAM | 4 KB work RAM, 1 KB video RAM, 256 B sprite RAM |

## 2. ROM files (MAME set `zaxxon`, "set 1, rev D")

| file | loads at | size | contents |
|---|---|---|---|
| zaxxon_rom3d.u27 | CPU 0000 | 8K | program |
| zaxxon_rom2d.u28 | CPU 2000 | 8K | program |
| zaxxon_rom1d.u29 | CPU 4000 | 4K | program (test mode at 4A82) |
| zaxxon_rom14.u68 | gfx_tx 0000 | 2K | fg characters, bit plane 0 |
| zaxxon_rom15.u69 | gfx_tx 0800 | 2K | fg characters, bit plane 1 |
| zaxxon_rom6.u113 | gfx_bg 0000 | 8K | bg tiles plane 0 |
| zaxxon_rom5.u112 | gfx_bg 2000 | 8K | bg tiles plane 1 |
| zaxxon_rom4.u111 | gfx_bg 4000 | 8K | bg tiles plane 2 |
| zaxxon_rom11.u77 | gfx_spr 0000 | 8K | sprites plane 0 |
| zaxxon_rom12.u78 | gfx_spr 2000 | 8K | sprites plane 1 |
| zaxxon_rom13.u79 | gfx_spr 4000 | 8K | sprites plane 2 |
| zaxxon_rom8.u91 | tilemap 0000 | 8K | bg map: tile code bits 0-7 (first half) |
| zaxxon_rom7.u90 | tilemap 2000 | 8K | bg map: tile code bits 0-7 (second half) |
| zaxxon_rom10.u93 | tilemap 4000 | 8K | bg map: code bits 8-9 + colour (first half) |
| zaxxon_rom9.u92 | tilemap 6000 | 8K | bg map: code bits 8-9 + colour (second half) |
| mro16.u76 | prom 000 | 256 | colour palette (BBGGGRRR) |
| zaxxon.u72 | prom 100 | 256 | fg character colour per screen strip |

**Note the bg map load order: rom8, rom7, rom10, rom9.**  The program ROMs are
*not* encrypted in this set (Super Zaxxon / Future Spy / `zaxxonj` are).

## 3. CPU memory map

| address | mirror mask | R/W | function |
|---|---|---|---|
| 0000-5FFF | | R | program ROM (0000-4FFF populated) |
| 6000-6FFF | | RW | work RAM (4 KB; stack top 6C00) |
| 8000-83FF | 1C00 | RW | video RAM (32 × 32 fg character codes) |
| A000-A0FF | 1F00 | RW | sprite RAM (only 00-7F is displayed: 32 × 4 bytes) |
| C000 | 18FC | R | **SW00** player 1: b0 R, b1 L, b2 D, b3 U, b4 fire (active high) |
| C001 | 18FC | R | **SW01** player 2 (cocktail): b0 R, b1 L, b2 U, b3 D, b4 fire |
| C002 | 18FC | R | **DSW02** (see §7) |
| C003 | 18FC | R | **DSW03** coinage: b0-3 coin B, b4-7 coin A |
| C100 | 18FF | R | **SW100**: b2 start 1, b3 start 2, b5 coin A, b6 coin B, b7 service coin |
| C000-C007 | 18F8 | W | LS259 latch U55, data bit 0 (see §4) |
| E03C-E03F | 1F00 | RW | 8255 PPI: port A, B, C, control (sound) |
| E0F0-E0F3 | 1F00 | W | LS259 latch U56 q0-q3 |
| E0F8-E0FB | 1F00 | W | LS259 latch U56 q4-q7 **and** background position |

The game itself uses the mirrors **FF3C-FF3F** (PPI) and **FFF0-FFFB** (latch U56).
Coins: there is no lockout; the board latches each coin pulse and the program
clears the latch by writing 0 then 1 to the coin enable bit (see `irq_main`, 00B3).

## 4. Output latches

**U55 (C000-C007, data bit 0)**

| addr | bit | name | use |
|---|---|---|---|
| C000 | q0 | COIN EN A | 0 clears the coin A latch |
| C001 | q1 | COIN EN B | 0 clears the coin B latch |
| C002 | q2 | SERV EN | 0 clears the service coin latch |
| C003 | q3 | COUNT A | coin counter A |
| C004 | q4 | COUNT B | coin counter B |
| C006 | q6 | FLIP | **0 = flip screen** (cocktail player 2), 1 = normal |

**U56 (E0F0-E0FB, used as FFF0-FFFB)**

| addr | bit | name | use |
|---|---|---|---|
| FFF0 | q0 | INTON | 1 = VBLANK interrupt enabled; 0 also clears a pending interrupt |
| FFF1 | q1 | CREF1 / FG colour | 1 = fg characters use palette bank 0x80 (test mode only) |
| FFF8 | q4 + | BG_POS_LO | background position bits 0-7 |
| FFF9 | q5 + | BG_POS_HI | background position bits 8-10 |
| FFFA | q6 | CREF3 / BG colour | 1 = bg uses palette bank 0x80 ("reddish") |
| FFFB | q7 | BEN | 1 = background enabled (0 = black) |

The game writes FFF8/FFF9 as a 16-bit store `ld (0xfff8),hl` every frame
(`player_ship_update` at 36CE copies `bg_scroll` 62B4).

## 5. Video

Draw order (back to front): **background → sprites → foreground characters**.
All three use the 256-entry palette PROM (index = bank·128 + colour·8 + pixel).

### 5.1 Palette (mro16.u76)

Each byte `BBGGGRRR`.  R and G use 1K/470/220 Ω, B uses 470/220 Ω, all into a
470 Ω load; MAME normalises so the brightest channel sum is 255.  The resulting
table (RGB888 + RGB565) is in [`docs/palette.txt`](palette.txt).

### 5.2 Foreground characters (text layer)

* 32 × 32 tiles of 8 × 8, code = `videoram[row*32 + col]` (unrotated frame).
* 2 bpp planar: rom14 = bit 0, rom15 = bit 1; pixel bit 7 of each byte is the left pixel.
* Colour is **not** per tile: `colour = PROM_u72[col + 32*(row/4)] & 0x0F`
  (each 8-pixel column of 4 rows shares a colour); pen = fg_bank + colour·8 + pixel.
* Pixel 0 is transparent.  Flip (FLIP=0) flips the whole layer in X and Y.
* Because the monitor is rotated, text that reads left→right is written with a
  VRAM stride of −32.  Blank = 0x10 (power-up) or 0x60 (`clear_screen`).

Character set (see `gfx/chars.png`): `00-09` = 0-9, `10` = space, `11-2A` = A-Z,
`2B` `.`, `2C` `-`, `2E` `:`, `30/31` `< >`, `32/33` roman I / II, `36` `!`,
`3F` = string terminator (in the program, not a glyph), `50-7F` the same font in a
second style, `D3/DB` altimeter bar, `F9/FA` ©.

### 5.3 Background (isometric playfield)

* A 32 × 512 tile map = **256 × 4096 pixel** playfield, fixed in ROM.
  `idx = row*32 + col` (0-16383), `code = map[idx] | (map[idx+0x4000] & 3) << 8`,
  `colour = map[idx+0x4000] >> 4`, pen = bg_bank + colour·8 + pixel.
* Tiles 8 × 8 × 3 bpp planar, rom6 = bit 0, rom5 = bit 1, rom4 = bit 2.
* For screen line *y* and column *x* (non-flipped):

```
vf   = y                                   (y ^ 0xFF when flipped)
srcy = (vf + ((bg_position << 1) ^ 0xFFF) + 1) & 0xFFF
srcx = ((x ^ flipmask) + ((vf >> 1) ^ 0xFF) + 1 + 0x3F) & 0xFF   (flipmask = 0xFF when flipped)
pixel = playfield[srcy][srcx]
```

  The `vf >> 1` term skews every line by half a pixel per line – that *is* the
  isometric diagonal; the CPU only changes the 11-bit `bg_position`.
  When BEN = 0 the layer is black.  `gfx/background_map.png` is the whole
  playfield rendered with this formula.

### 5.4 Sprites

* Sprite RAM A000-A07F: 32 entries × 4 bytes, drawn from entry 31 down to 0
  (entry 0 on top).  The game builds them in RAM at 6900 and copies them every
  VBLANK (`irq_main`, 0069).

| byte | meaning |
|---|---|
| 0 | Y (see formula) |
| 1 | b0-5 sprite code (64 sprites), **b6 flip X**, **b7 flip Y** |
| 2 | b0-4 colour (palette = colour·8 + pixel) |
| 3 | X (see formula) |

* 32 × 32 × 3 bpp, rom11 = bit 0, rom12 = bit 1, rom13 = bit 2; 128 bytes per
  sprite, byte offset of (x,y) = `(x/8)*8 + (y/8)*32 + (y%8)`.  Pen 0 transparent.
* Position decoding (line-buffer hardware, non-flipped):
  `sx = (byte3 + 0xF0) & 0xFF`; `sy` = smallest line for which
  `((byte0 + 0xF2) + line) & 0xE0 == 0xE0`, plus one.  Both wrap at 256.
  See `find_minimum_x/y()` in `port/zaxxon_video.c` for the exact flipped variant.
* Writing 0xFF to all four bytes puts a sprite off screen (`clear_sprites`).

## 6. Sound (8255 PPI at FF3C-FF3F)

The program writes `0x80` to FF3F (mode 0, all outputs).  Outputs are **active
low**: writing 0 to a bit starts/triggers the sound, 1 stops it.  In RAM the game
keeps them active-high in `snd_ship`/`snd_a`/`snd_b`/`snd_c` (603B-603E) and
`sound_update` (015A) inverts and writes them once per frame; one-shot bits are
pulsed low then back high.  Sound is skipped when DSW02 bit 6 (sound) is off and
in demo mode.

| port | bit | sound (MAME sample) | type |
|---|---|---|---|
| A | 0-1 | player ship A/B: engine volume (2 bits) | level |
| A | 2 | player ship C: background noise (`05.wav`) | loop while 0 |
| A | 3 | player ship D: asteroid/space noise (`04.wav`) | loop while 0 |
| A | 4 | homing missile (`03.wav`) | loop while 0 |
| A | 5 | base missile (`02.wav`) | one-shot on 1→0 |
| A | 6 | laser / force field (`01.wav`) | loop while 0 |
| A | 7 | battleship / Zaxxon robot (`00.wav`) | loop while 0 |
| B | 4 | S-EXP small explosion (`11.wav`) | one-shot |
| B | 5 | M-EXP ship explosion (`10.wav`) | one-shot (not retriggered while playing) |
| B | 7 | cannon / player shot (`08.wav`) | one-shot |
| C | 0 | shot / enemy fire (`23.wav`) | one-shot (also pulsed on coin insert) |
| C | 2 | alarm 2 (target lock) (`21.wav`) | one-shot |
| C | 3 | alarm 3 (low fuel) (`20.wav`) | one-shot (not retriggered while playing) |

`port/pc_sim` writes a log of every port change (`*_sound.log`) which you can
use to test a sound back-end.  The original circuits are analog; on a port use
the MAME sample set or synthesise them.

## 7. Dip switches

**DSW02 (C002)** default 0x7F

| bits | function |
|---|---|
| 0-1 | bonus life: 11 = 10000, 01 = 20000, 10 = 30000, 00 = 40000 |
| 2, 3 | unused |
| 4-5 | lives: 11 = 3, 01 = 4, 10 = 5, 00 = free play |
| 6 | sound: 1 = on |
| 7 | cabinet: 0 = upright, 1 = cocktail |

**DSW03 (C003)** default 0x33 (1 coin / 1 credit both slots): low nibble coin B,
high nibble coin A; 0x3 = 1C/1C, 0xB = 2C/1C, 0x7 = 3C/1C, 0xF = 4C/1C,
0xD = 1C/2C, 0x5 = 1C/3C, 0x9 = 1C/4C, 0x1 = 1C/5C, 0xE = 1C/6C (full list in MAME).
The program turns a setting into a (fraction, credits) pair with the table at 0650.

## 8. Interrupts and timing

* VBLANK (line 240) asserts /INT if INTON = 1.  The handler (RST 38) first
  writes INTON = 0 (which also releases /INT), runs **the whole game for one
  frame**, then writes INTON = 1 and returns.  The main loop outside the IRQ only
  services the task queue.
* The service switch pulses /NMI → 0066 → `test_mode` (RAM/ROM test, input,
  dip switch and output tests).  The test mode sets RAM 6C00 bit 0 so later
  VBLANKs go to `test_mode_irq` (4BC0).
* CPU budget: 3.041 MHz / 60 Hz = **50 687 T-states per frame**.
