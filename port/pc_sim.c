/*
 * pc_sim.c - headless PC test harness for the Zaxxon port kit.
 *
 * Runs the original ROMs on z80.c + zaxxon_machine.c, renders frames with
 * zaxxon_video.c and writes rotated PPM screenshots (224 x 256, as seen on
 * the cabinet).  Also logs the sound-port writes so a port can check its
 * sound mapping.
 *
 *   cc -O2 -o pc_sim pc_sim.c z80.c zaxxon_machine.c zaxxon_video.c
 *   ./pc_sim <romdir> [frames] [shot_every] [outprefix] [script] [watch]
 *
 * script: a comma separated list of frame:action where action is
 *   coin | start1 | start2 | fire | up | down | left | right | release | test
 *   e.g.  "600:coin,700:start1,800:fire,820:release"
 * watch: comma separated RAM addresses (hex) printed whenever they change,
 *   e.g.  "6067,6407" (lives, ship state)
 *
 * Build with -DCOVERAGE to dump <outprefix>_coverage.bin: one byte per
 * address 0000-4FFF, 1 = an instruction started there.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "zaxxon_machine.h"

static int load(const char *dir, const char *name, uint8_t *dst, size_t size)
{
    char path[1024];
    snprintf(path, sizeof path, "%s/%s", dir, name);
    FILE *f = fopen(path, "rb");
    if (!f) { fprintf(stderr, "cannot open %s\n", path); return 0; }
    size_t n = fread(dst, 1, size, f);
    fclose(f);
    if (n != size) { fprintf(stderr, "%s: short read\n", path); return 0; }
    return 1;
}

static zaxxon_machine M;
#ifdef COVERAGE
static uint8_t coverage[0x10000];   /* executed opcode addresses */
#endif
static zaxxon_gfx G;
static uint8_t gfx_chars[ZAXXON_CHARS_SIZE], gfx_tiles[ZAXXON_TILES_SIZE], gfx_sprites[ZAXXON_SPRITES_SIZE];
static FILE *sndlog;

static void sound_write(void *user, int port, uint8_t v)
{
    (void)user;
    static uint8_t last[4] = { 0xff, 0xff, 0xff, 0xff };
    if (sndlog && last[port] != v) {
        fprintf(sndlog, "%llu port%c %02x\n",
                (unsigned long long)(M.cpu.cycles / ZAXXON_CYCLES_FRAME), "ABCX"[port], v);
        last[port] = v;
    }
}

static void screenshot(const char *path)
{
    static uint8_t frame[256][256];
    zaxxon_video_regs r;
    zaxxon_video_state(&M, &r);
    for (int y = 0; y < 256; y++)
        zaxxon_render_line(&G, &r, y, frame[y]);
    FILE *f = fopen(path, "wb");
    if (!f) return;
    /* rotate 90 degrees clockwise (ROT90): screen(x', y') = frame(y = 255 - x' ... ) */
    int W = ZAXXON_VISIBLE_Y1 - ZAXXON_VISIBLE_Y0 + 1, H = 256;
    fprintf(f, "P6\n%d %d\n255\n", W, H);
    for (int sy = 0; sy < H; sy++)
        for (int sx = 0; sx < W; sx++) {
            int fy = ZAXXON_VISIBLE_Y1 - sx;      /* unrotated line   */
            int fx = sy;                          /* unrotated column */
            const uint8_t *c = G.palette_rgb[frame[fy][fx]];
            fputc(c[0], f); fputc(c[1], f); fputc(c[2], f);
        }
    fclose(f);
}

int main(int argc, char **argv)
{
    const char *dir = argc > 1 ? argv[1] : ".";
    int frames = argc > 2 ? atoi(argv[2]) : 600;
    int every = argc > 3 ? atoi(argv[3]) : 60;
    const char *prefix = argc > 4 ? argv[4] : "shot";
    const char *script = argc > 5 ? argv[5] : "";
    /* optional: comma separated RAM addresses (hex) to log when they change */
    const char *watch = argc > 6 ? argv[6] : "";
    unsigned watch_addr[16];
    int nwatch = 0, watch_last[16];
    for (const char *w = watch; *w && nwatch < 16; ) {
        watch_addr[nwatch] = (unsigned)strtoul(w, NULL, 16);
        watch_last[nwatch++] = -1;
        w = strchr(w, ',');
        if (!w) break;
        w++;
    }

    static uint8_t rom[0x5000], tx[0x1000], bg[0x6000], spr[0x6000], map[0x8000], prom[0x200];
    int ok = load(dir, "zaxxon_rom3d.u27", rom, 0x2000) &&
             load(dir, "zaxxon_rom2d.u28", rom + 0x2000, 0x2000) &&
             load(dir, "zaxxon_rom1d.u29", rom + 0x4000, 0x1000) &&
             load(dir, "zaxxon_rom14.u68", tx, 0x800) &&
             load(dir, "zaxxon_rom15.u69", tx + 0x800, 0x800) &&
             load(dir, "zaxxon_rom6.u113", bg, 0x2000) &&
             load(dir, "zaxxon_rom5.u112", bg + 0x2000, 0x2000) &&
             load(dir, "zaxxon_rom4.u111", bg + 0x4000, 0x2000) &&
             load(dir, "zaxxon_rom11.u77", spr, 0x2000) &&
             load(dir, "zaxxon_rom12.u78", spr + 0x2000, 0x2000) &&
             load(dir, "zaxxon_rom13.u79", spr + 0x4000, 0x2000) &&
             load(dir, "zaxxon_rom8.u91", map, 0x2000) &&
             load(dir, "zaxxon_rom7.u90", map + 0x2000, 0x2000) &&
             load(dir, "zaxxon_rom10.u93", map + 0x4000, 0x2000) &&
             load(dir, "zaxxon_rom9.u92", map + 0x6000, 0x2000) &&
             load(dir, "mro16.u76", prom, 0x100) &&
             load(dir, "zaxxon.u72", prom + 0x100, 0x100);
    if (!ok) return 1;

    G.chars = (uint8_t (*)[8][2])gfx_chars;
    G.tiles = (uint8_t (*)[8][4])gfx_tiles;
    G.sprites = (uint8_t (*)[32][16])gfx_sprites;
    zaxxon_gfx_decode(&G, tx, bg, spr, map, prom);
    zaxxon_init(&M, rom);
    M.sound_write = sound_write;
    {
        char p[1024];
        snprintf(p, sizeof p, "%s_sound.log", prefix);
        sndlog = fopen(p, "w");
    }

    for (int fr = 0; fr < frames; fr++) {
        /* scripted input */
        const char *s = script;
        while (s && *s) {
            int at = atoi(s);
            const char *c = strchr(s, ':');
            if (!c) break;
            c++;
            if (at == fr) {
                if (!strncmp(c, "coin", 4)) zaxxon_insert_coin(&M, 0);
                else if (!strncmp(c, "start1", 6)) M.sw100 |= IN_START1;
                else if (!strncmp(c, "start2", 6)) M.sw100 |= IN_START2;
                else if (!strncmp(c, "fire", 4)) M.sw00 |= IN_FIRE;
                else if (!strncmp(c, "up", 2)) M.sw00 |= IN_UP;
                else if (!strncmp(c, "down", 4)) M.sw00 |= IN_DOWN;
                else if (!strncmp(c, "left", 4)) M.sw00 |= IN_LEFT;
                else if (!strncmp(c, "right", 5)) M.sw00 |= IN_RIGHT;
                else if (!strncmp(c, "release", 7)) { M.sw00 = 0; M.sw100 = 0; }
                else if (!strncmp(c, "test", 4)) zaxxon_service_switch(&M);
            }
            s = strchr(c, ',');
            if (s) s++;
        }
#ifdef COVERAGE
        {   /* same as zaxxon_run_frame(), one instruction at a time */
            int done = 0;
            while (done < ZAXXON_CYCLES_FRAME * 240 / 264) { coverage[M.cpu.pc] = 1; done += z80_step(&M.cpu); }
            if (M.latch2 & 1) z80_set_irq(&M.cpu, 1);
            done = 0;
            while (done < ZAXXON_CYCLES_FRAME * 24 / 264) { coverage[M.cpu.pc] = 1; done += z80_step(&M.cpu); }
        }
#else
        zaxxon_run_frame(&M);
#endif
        for (int i = 0; i < nwatch; i++) {
            int v = M.ram[watch_addr[i] & 0x0fff];
            if (v != watch_last[i]) {
                printf("frame %5d  %04X = %02X\n", fr + 1, watch_addr[i], v);
                watch_last[i] = v;
            }
        }
        if (every > 0 && (fr + 1) % every == 0) {
            char p[1024];
            snprintf(p, sizeof p, "%s_%05d.ppm", prefix, fr + 1);
            screenshot(p);
        }
    }
    printf("ran %d frames, %llu cycles, pc=%04x\n", frames,
           (unsigned long long)M.cpu.cycles, M.cpu.pc);
    if (sndlog) fclose(sndlog);
#ifdef COVERAGE
    {
        char p[1024];
        snprintf(p, sizeof p, "%s_coverage.bin", prefix);
        FILE *f = fopen(p, "wb");
        if (f) { fwrite(coverage, 1, 0x5000, f); fclose(f); }
    }
#endif
    return 0;
}
