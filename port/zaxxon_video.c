/*
 * zaxxon_video.c - Zaxxon video hardware, scanline renderer.  See zaxxon_video.h
 */
#include "zaxxon_video.h"
#include <string.h>

static void make_sprite_tables(void);

/* ------------------------------------------------------------------------
 * palette: 8 bit PROM entry = BBGGGRRR, resistor DAC 1K/470/220 (blue 470/220)
 * with a 470 ohm load.  These are the exact values MAME's resnet code
 * computes for this network (pre-calculated so no floating point is needed).
 * --------------------------------------------------------------------- */
static void make_palette(zaxxon_gfx *g, const uint8_t *prom)
{
    /* Same evaluation as MAME's compute_resistor_weights(): for each bit n,
       Vout(n) = R0/(R0+R1) with R1 = Rn and R0 = 470 || (the other resistors);
       then all three guns are scaled by the same factor so the brightest
       sum is 255.  Runs once at start-up (floating point is fine here, or
       just use the precomputed table in gfx/palette.txt). */
    static const double res3[3] = { 1000.0, 470.0, 220.0 };
    static const double res2[2] = { 470.0, 220.0 };
    double w3[3], w2[2], s3 = 0, s2 = 0, scale;
    for (int n = 0; n < 3; n++) {
        double g0 = 1.0 / 470.0, g1 = 1e-12;
        for (int i = 0; i < 3; i++) { if (i == n) g1 += 1.0 / res3[i]; else g0 += 1.0 / res3[i]; }
        w3[n] = 255.0 * (1.0 / g0) / ((1.0 / g1) + (1.0 / g0));
        s3 += w3[n];
    }
    for (int n = 0; n < 2; n++) {
        double g0 = 1.0 / 470.0, g1 = 1e-12;
        for (int i = 0; i < 2; i++) { if (i == n) g1 += 1.0 / res2[i]; else g0 += 1.0 / res2[i]; }
        w2[n] = 255.0 * (1.0 / g0) / ((1.0 / g1) + (1.0 / g0));
        s2 += w2[n];
    }
    scale = 255.0 / s3;
    if (255.0 / s2 < scale) scale = 255.0 / s2;
    for (int i = 0; i < 256; i++) {
        uint8_t v = prom[i];
        double r = 0, gg = 0, b = 0;
        for (int k = 0; k < 3; k++) {
            if (v >> k & 1) r += w3[k] * scale;
            if (v >> (3 + k) & 1) gg += w3[k] * scale;
        }
        for (int k = 0; k < 2; k++)
            if (v >> (6 + k) & 1) b += w2[k] * scale;
        g->palette_rgb[i][0] = (uint8_t)(int)(r + 0.5);
        g->palette_rgb[i][1] = (uint8_t)(int)(gg + 0.5);
        g->palette_rgb[i][2] = (uint8_t)(int)(b + 0.5);
        g->palette565[i] = (uint16_t)(((g->palette_rgb[i][0] >> 3) << 11) |
                                      ((g->palette_rgb[i][1] >> 2) << 5) |
                                      (g->palette_rgb[i][2] >> 3));
    }
}

void zaxxon_gfx_decode(zaxxon_gfx *g, const uint8_t *tx, const uint8_t *bg,
                       const uint8_t *spr, const uint8_t *map, const uint8_t *prom)
{
    /* fg chars: 2 planes of 0x800, plane at 0x800 is the MSB */
    for (int t = 0; t < 256; t++)
        for (int y = 0; y < 8; y++)
            for (int x = 0; x < 8; x++) {
                int b0 = tx[t * 8 + y] >> (7 - x) & 1;
                int b1 = tx[0x800 + t * 8 + y] >> (7 - x) & 1;
                uint8_t *b = &g->chars[t][y][x >> 2];
                if ((x & 3) == 0) *b = 0;
                *b |= (uint8_t)((b1 << 1 | b0) << ((x & 3) * 2));
            }
    /* bg tiles: 3 planes of 0x2000 (rom6 = bit0, rom5 = bit1, rom4 = bit2) */
    for (int t = 0; t < 1024; t++)
        for (int y = 0; y < 8; y++)
            for (int x = 0; x < 8; x++) {
                int v = 0;
                for (int p = 2; p >= 0; p--)
                    v = v << 1 | (bg[p * 0x2000 + t * 8 + y] >> (7 - x) & 1);
                if (x & 1) g->tiles[t][y][x >> 1] |= (uint8_t)(v << 4);
                else       g->tiles[t][y][x >> 1] = (uint8_t)v;
            }
    /* sprites: 32x32, 3 planes of 0x2000 (rom11 = bit0 ... rom13 = bit2),
       128 bytes per sprite: byte = (x/8)*8 + (y/8)*32 + (y%8) */
    for (int s = 0; g->sprites && s < 64; s++)
        for (int y = 0; y < 32; y++)
            for (int x = 0; x < 32; x++) {
                int off = s * 128 + (x >> 3) * 8 + (y >> 3) * 32 + (y & 7);
                int v = 0;
                for (int p = 2; p >= 0; p--)
                    v = v << 1 | (spr[p * 0x2000 + off] >> (7 - (x & 7)) & 1);
                if (x & 1) g->sprites[s][y][x >> 1] |= (uint8_t)(v << 4);
                else       g->sprites[s][y][x >> 1] = (uint8_t)v;
            }
    g->tilemap = map;
    memcpy(g->char_color, prom + 0x100, 0x100);
    make_palette(g, prom);
    make_sprite_tables();
}

/* ------------------------------------------------------------------------
 * background: a 256 x 4096 pixel playfield built from 32 x 512 tiles.
 * The hardware adds the scroll value to the line and skews every line by
 * half its line number -> the diagonal (isometric) scrolling.
 * --------------------------------------------------------------------- */

/* sprite Y/X decoding exactly as the line-buffer hardware does it */
static int find_minimum_y(uint8_t value, int flip)
{
    int flipmask = flip ? 0xff : 0x00;
    int flipconst = flip ? 0xef : 0xf1;
    int y;
    for (y = 0; y < 256; y += 16) {
        int sum = (value + flipconst + 1) + (y ^ flipmask);
        if ((sum & 0xe0) == 0xe0) break;
    }
    for (;;) {
        int sum = (value + flipconst + 1) + ((y - 1) ^ flipmask);
        if ((sum & 0xe0) != 0xe0) break;
        y--;
    }
    return (y + 1) & 0xff;
}

static int find_minimum_x(uint8_t value, int flip)
{
    int flipmask = flip ? 0xff : 0x00;
    int x = (value + 0xef + 1) ^ flipmask;
    if (flipmask) x -= 31;
    return x & 0xff;
}

/* the two functions above, tabulated once (they only depend on the byte) */
static uint8_t sprite_y_tab[2][256], sprite_x_tab[2][256];

static void make_sprite_tables(void)
{
    for (int f = 0; f < 2; f++)
        for (int v = 0; v < 256; v++) {
            sprite_y_tab[f][v] = (uint8_t)find_minimum_y((uint8_t)v, f);
            sprite_x_tab[f][v] = (uint8_t)find_minimum_x((uint8_t)v, f);
        }
}

ZX_HOT void zaxxon_render_line(const zaxxon_gfx *g, const zaxxon_video_regs *r, int y, uint8_t *out)
{
    const int flip = r->flip;
    const int flipmask = flip ? 0xff : 0x00;

    /* ---- background: the 32 tiles of the source row are decoded once into a
       256-pixel line; within a line the skew is constant, so the output is
       that line rotated by the skew (reversed when flipped):
       out[x] = line[((x ^ flipmask) + skew) & 0xff] */
    if (r->bg_enable) {
        int colorbase = r->bg_color ? 0x80 : 0;
        int flipoffs = flip ? 0x38 + 7 : 0x40 - 1;
        int vf = y ^ flipmask;
        int srcy = (vf + ((r->bg_position << 1) ^ 0xfff) + 1) & 0xfff;
        int skew = (((vf >> 1) ^ 0xff) + 1 + flipoffs) & 0xff;
        const uint8_t *maprow = g->tilemap + (srcy >> 3) * 32;
        uint8_t line[256];
        uint8_t *d = line;
        for (int c = 0; c < 32; c++, d += 8) {
            int attr = maprow[c + 0x4000];
            const uint8_t *t = g->tiles[maprow[c] | (attr & 3) << 8][srcy & 7];
            uint8_t col = (uint8_t)((attr >> 4) * 8 + colorbase);
            for (int k = 0; k < 4; k++) {             /* low nibble = even pixel */
                d[2 * k]     = (uint8_t)(col + (t[k] & 7));
                d[2 * k + 1] = (uint8_t)(col + (t[k] >> 4 & 7));
            }
        }
        if (!flip) {
            memcpy(out, line + skew, (size_t)(256 - skew));
            memcpy(out + 256 - skew, line, (size_t)skew);
        } else {
            for (int x = 0; x < 256; x++)
                out[x] = line[(255 - x + skew) & 0xff];
        }
    } else {
        memset(out, 0, 256);    /* PROM entry 0 is black */
    }

    /* ---- sprites: entries 0x7C down to 0x00, so entry 0 ends up on top */
    for (int offs = 0x7c; offs >= 0; offs -= 4) {
        const uint8_t *s = &r->spriteram[offs];
        int line = (y - sprite_y_tab[flip][s[0]]) & 0xff;   /* wraps like the hardware */
        if (line >= 32) continue;
        int flipy = ((s[1] ^ flipmask) & 0x80) != 0;
        int flipx = ((s[1] ^ flipmask) & 0x40) != 0;
        int code = s[1] & 0x3f;
        int color = (s[2] & 0x1f) * 8;
        int sx = sprite_x_tab[flip][s[3]];
        const uint8_t *row = g->sprites[code][flipy ? 31 - line : line];
        for (int b = 0; b < 16; b++) {               /* 2 pixels per byte */
            int v = row[b];
            if (!v) continue;
            int lo = v & 7, hi = v >> 4 & 7;
            int i0 = flipx ? 31 - 2 * b : 2 * b;     /* screen offset of pixel 2b */
            int i1 = flipx ? i0 - 1 : i0 + 1;
            if (lo) out[(sx + i0) & 0xff] = (uint8_t)(color + lo);
            if (hi) out[(sx + i1) & 0xff] = (uint8_t)(color + hi);
        }
    }

    /* ---- foreground characters (pen 0 transparent), one 8-pixel cell at a time */
    {
        int base = r->fg_color ? 0x80 : 0;
        int ty = flip ? 255 - y : y;
        int row = ty >> 3;
        for (int col = 0; col < 32; col++) {
            const uint8_t *cp = g->chars[r->videoram[row * 32 + col]][ty & 7];
            unsigned bits = cp[0] | cp[1] << 8;           /* 2 bits per pixel */
            if (!bits) continue;                           /* empty cell row */
            int cbase = base + (g->char_color[col + 32 * (row >> 2)] & 0x0f) * 8;
            for (int i = 0; i < 8; i++) {
                int px = bits >> (i * 2) & 3;
                if (px) {
                    int tx = col * 8 + i;
                    out[flip ? 255 - tx : tx] = (uint8_t)(cbase + px);
                }
            }
        }
    }
}
