/*
 * zaxxon_video.h - reference implementation of the Zaxxon video hardware
 * (Sega 1982, "ZAXXON-VIDEO" board) as a scanline renderer.
 *
 * Derived from the schematics-level description in MAME's zaxxon_v.cpp and
 * the ROM layout in zaxxon.cpp.  Pure C99, no allocation, no floating point
 * at render time - suitable for an ESP32 (render one line, DMA it out).
 *
 * Coordinates: everything is in the *unrotated* 256 x 256 frame the board
 * generates (visible lines 16..239, 256 pixels each).  The cabinet monitor
 * is rotated 90 degrees clockwise (MAME ROT90), so one rendered line is one
 * column on the physical screen (224 x 256 portrait).
 *
 * Layers, back to front:  background (isometric playfield, 3bpp)
 *                         sprites    (32x32, 3bpp, 32 of them)
 *                         foreground (8x8 text tiles, 2bpp)
 * Output: palette index 0..255; convert with zaxxon_video.palette565[] or
 * palette_rgb[].
 */
#ifndef ZAXXON_VIDEO_H
#define ZAXXON_VIDEO_H

#include <stdint.h>

/* ZX_HOT marks the hot-path functions; an ESP32 build defines it as IRAM_ATTR */
#ifndef ZX_HOT
#define ZX_HOT
#endif

#define ZAXXON_SCREEN_W     256
#define ZAXXON_SCREEN_H     256
#define ZAXXON_VISIBLE_Y0   16      /* first visible line  */
#define ZAXXON_VISIBLE_Y1   239     /* last visible line   */

/* sizes of the decoded graphics arrays (one byte per pixel, pen 0..7) */
#define ZAXXON_CHARS_SIZE    (256 * 8 * 2)      /* 4 KB: 4 pixels per byte */
#define ZAXXON_TILES_SIZE    (1024 * 8 * 4)     /* 32 KB: 2 pixels per byte */
#define ZAXXON_SPRITES_SIZE  (64 * 32 * 16)     /* 32 KB: 2 pixels per byte */

typedef struct zaxxon_gfx {
    /* decoded graphics; the caller supplies the storage before
       zaxxon_gfx_decode(), so a port can place them (fast RAM if possible:
       they are read for every pixel); 68 KB in total */
    uint8_t (*chars)[8][2];         /* [256]  fg characters, 2bpp, ZAXXON_CHARS_SIZE,
                                       pixel x at bits 2*(x%4) of byte x/4 */
    uint8_t (*tiles)[8][4];         /* [1024] bg tiles,      3bpp, ZAXXON_TILES_SIZE,
                                       pixel x in byte x/2: low nibble even x, high odd */
    uint8_t (*sprites)[32][16];     /* [64]   sprites,       3bpp, ZAXXON_SPRITES_SIZE, packed like tiles */
    const uint8_t *tilemap;         /* bg map ROMs (not copied): code lo [0..3fff], code hi/color [4000..7fff] */
    uint8_t char_color[0x100];      /* PROM u72: colour of each 8x32 pixel fg strip */
    uint8_t palette_rgb[256][3];
    uint16_t palette565[256];
} zaxxon_gfx;

/* The registers the CPU can write that affect the picture. */
typedef struct zaxxon_video_regs {
    const uint8_t *videoram;        /* 0x400 bytes (8000-83FF) */
    const uint8_t *spriteram;       /* 0x100 bytes (A000-A0FF), only 0x00-0x7F is used */
    uint16_t bg_position;           /* 11 bits, FFF8/FFF9 */
    uint8_t  bg_enable;             /* FFFB bit0 */
    uint8_t  bg_color;              /* FFFA bit0 -> palette bank 0x80 */
    uint8_t  fg_color;              /* FFF1 bit0 -> palette bank 0x80 */
    uint8_t  flip;                  /* 1 = screen flipped (cocktail P2): C006 written 0 */
} zaxxon_video_regs;

/*
 * Decode the graphics ROMs.  Set g->chars, g->tiles and g->sprites to
 * ZAXXON_CHARS_SIZE / ZAXXON_TILES_SIZE / ZAXXON_SPRITES_SIZE bytes of storage
 * first.  The map ROM is used in place and must stay valid.  A NULL g->sprites
 * is left alone: point it at pre-decoded sprites instead (e.g. in flash, see
 * tools/make_rom_header.py).
 *   tx   : zaxxon_rom14.u68 + zaxxon_rom15.u69                 (0x1000)
 *   bg   : zaxxon_rom6.u113 + rom5.u112 + rom4.u111            (0x6000)
 *   spr  : zaxxon_rom11.u77 + rom12.u78 + rom13.u79            (0x6000)
 *   map  : zaxxon_rom8.u91 + rom7.u90 + rom10.u93 + rom9.u92   (0x8000)  NOTE ORDER
 *   prom : mro16.u76 + zaxxon.u72                              (0x200)
 */
void zaxxon_gfx_decode(zaxxon_gfx *g, const uint8_t *tx, const uint8_t *bg,
                       const uint8_t *spr, const uint8_t *map, const uint8_t *prom);

/* Render one scanline (y = 0..255 in the unrotated frame) into 256 palette indices. */
void zaxxon_render_line(const zaxxon_gfx *g, const zaxxon_video_regs *r, int y, uint8_t *out);

#endif
