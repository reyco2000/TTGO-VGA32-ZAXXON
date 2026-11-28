/*
 * Zaxxon on the LilyGO / TTGO VGA32 (ESP32, VGA RGB222, PS/2).  PSRAM is not
 * used (so no PSRAM cache workaround is needed): ROMs and pre-decoded sprites
 * are read from flash, tiles, chars and the frame buffers are in internal RAM.
 *
 * The original ROMs run on the port kit in port/ (Z80 core + board model +
 * scanline renderer).  Core 1 emulates one board frame per VGA frame (paced by
 * vsync, 60.3 Hz); core 0 renders the latest finished frame into a hidden
 * buffer which is swapped in at vsync (frames are skipped on screen if the
 * renderer is slower, the game itself never waits for it).
 *
 * The 256x224 board picture is rotated 90 degrees like the cabinet monitor and
 * shown 1:1 (224 x 256) in the middle of a 400x300 VGA mode (800x600 timing,
 * every line sent twice).  There is no VGA framebuffer: VGADirectController
 * asks for each pair of scanlines just before it is sent.
 * Sound: the MAME samples, mixed into the DAC on GPIO 25.
 */
#include <Arduino.h>
#include "fabgl.h"
#if ZX_SDBOOT
#include "esp_partition.h"
#endif
#include "zaxxon_roms.h"
#include "zaxxon_samples.h"
extern "C" {
#include "zaxxon_machine.h"
}

/* 1 = arrow up climbs; 0 = arcade stick (pull back / arrow down climbs) */
#ifndef ZX_INVERT_Y
#define ZX_INVERT_Y 0
#endif

static const int SCREEN_W = 400, SCREEN_H = 300;
static const int GAME_W = ZAXXON_VISIBLE_Y1 - ZAXXON_VISIBLE_Y0 + 1;   /* 224 */
static const int GAME_H = 256;
static const int X0 = (SCREEN_W - GAME_W) / 2;                        /* 88 */
static const int Y0 = (SCREEN_H - GAME_H) / 2;                        /* 22 */
static const int LINES_PER_CALLBACK = 2;
static_assert(X0 % 4 == 0 && GAME_W % 4 == 0, "rows are stored pre-swapped in 32-bit units");

static fabgl::VGADirectController VGA;
static fabgl::PS2Controller PS2;

static zaxxon_machine M;           /* internal RAM: the Z80 fetches from M.rom */
static zaxxon_gfx gfx, *G = &gfx;  /* packed graphics: tiles + chars in RAM, sprites in flash */
static uint8_t pal[256];           /* palette index -> raw VGA pixel */
static uint8_t border_px;          /* raw black pixel */

/* two 224x256 frames of raw VGA pixels (internal RAM): one shown, one drawn.
   Rows are stored in I2S output order (VGA_PIXELINROW: x ^ 2) so the scanline
   callback only has to copy them. */
static uint8_t *gamebuf[2];
static volatile int shown;         /* buffer the scanline callback reads */
static volatile int pending = -1;  /* finished buffer waiting for vsync */
static TaskHandle_t emu_task;

/* video state handed from the emulation task to the render task */
static struct {
    uint8_t videoram[0x400];
    uint8_t spriteram[0x100];
    zaxxon_video_regs regs;
} snap;
static volatile bool render_busy;
static TaskHandle_t render_task;

static volatile uint32_t emu_frames, drawn_frames, emu_us, render_us;

/* ---------------------------------------------------------------- sound
 * The board has no sound CPU: the 8255 outputs (active low) switch analog
 * circuits.  They are replayed with the MAME samples, using the same edge
 * logic as MAME's zaxxon_a.cpp.  The game (core 1) only posts start/stop
 * requests; the mixer runs in FabGL's DAC interrupt and alone owns the
 * play positions, so no locking is needed.
 */
struct SoundChan {
    const int8_t *data;
    uint32_t len;
    bool loop;
    volatile uint32_t start_seq;   /* written by the game: ++ = (re)start */
    volatile uint8_t on;           /* written by the game: 0 stops a loop */
    volatile uint16_t vol;         /* 0..256 */
    uint32_t seen_seq, pos;        /* mixer only */
    volatile uint8_t active;       /* written by the mixer */
};
static SoundChan chans[ZX_NUM_SAMPLES];
static uint8_t snd_last[3];

class ZaxxonMixer : public fabgl::WaveformGenerator {
public:
    void setFrequency(int) override { }
    int getSample() override;
};

int IRAM_ATTR ZaxxonMixer::getSample()
{
    int sum = 0;
    for (int i = 0; i < ZX_NUM_SAMPLES; i++) {
        SoundChan &c = chans[i];
        uint32_t seq = c.start_seq;
        if (seq != c.seen_seq) { c.seen_seq = seq; c.pos = 0; c.active = 1; }
        if (!c.active) continue;
        if (c.loop && !c.on) { c.active = 0; continue; }
        sum += c.data[c.pos] * c.vol;
        if (++c.pos >= c.len) {
            if (c.loop) c.pos = 0;
            else c.active = 0;
        }
    }
    sum >>= 9;                     /* /256 for vol, /2 headroom */
    return sum > 127 ? 127 : sum < -127 ? -127 : sum;
}

static fabgl::SoundGenerator *sound_gen;
static ZaxxonMixer mixer;

static void snd_start(int c) { chans[c].on = 1; chans[c].start_seq++; }
static void snd_stop(int c)  { chans[c].on = 0; }

static void sound_init(void)
{
    static const bool loops[ZX_NUM_SAMPLES] = { 1, 0, 1, 1, 0, 0, 0, 0, 0, 0, 1, 1 };
    for (int i = 0; i < ZX_NUM_SAMPLES; i++) {
        chans[i].data = zaxxon_samples[i].data;
        chans[i].len = zaxxon_samples[i].length;
        chans[i].loop = loops[i];
        chans[i].vol = 256;
    }
    sound_gen = new fabgl::SoundGenerator(ZX_SAMPLE_RATE, GPIO_NUM_25, fabgl::SoundGenMethod::DAC);
    sound_gen->setVolume(127);
    mixer.setVolume(127);
    mixer.enable(true);
    sound_gen->attach(&mixer);
    sound_gen->play(true);
}

static void sound_reset(void)
{
    memset(snd_last, 0xff, sizeof snd_last);
    for (int i = 0; i < ZX_NUM_SAMPLES; i++) snd_stop(i);
}

/* port 0 = A, 1 = B, 2 = C, 3 = control; a sound starts on a 1 -> 0 edge */
static void sound_write(void *, int port, uint8_t v)
{
    if (port > 2) return;
    uint8_t fell = snd_last[port] & ~v, rose = ~snd_last[port] & v;
    snd_last[port] = v;
    auto loop = [&](uint8_t bit, int c) {
        if (fell & bit) snd_start(c);
        if (rose & bit) snd_stop(c);
    };
    switch (port) {
    case 0:
        chans[10].vol = chans[11].vol = 128 + 40 * (v & 3);   /* engine: 0.5 + 0.157 * v */
        loop(0x04, 10);                 /* player ship C: background noise */
        loop(0x08, 11);                 /* player ship D: asteroid noise */
        loop(0x10, 0);                  /* homing missile */
        if (fell & 0x20) snd_start(1);  /* base missile */
        loop(0x40, 2);                  /* laser / force field */
        loop(0x80, 3);                  /* battleship */
        break;
    case 1:
        if (fell & 0x10) snd_start(4);                       /* small explosion */
        if ((fell & 0x20) && !chans[5].active) snd_start(5); /* ship explosion */
        if (fell & 0x80) snd_start(6);                       /* cannon */
        break;
    case 2:
        if (fell & 0x01) snd_start(7);                       /* shot */
        if (fell & 0x04) snd_start(8);                       /* alarm 2 */
        if ((fell & 0x08) && !chans[9].active) snd_start(9); /* alarm 3 */
        break;
    }
}

/* VGA interrupt: fill the next LINES_PER_CALLBACK scanlines */
static void IRAM_ATTR draw_scanlines(void *, uint8_t *dest, int scanLine)
{
    const uint8_t *frame = gamebuf[shown];
    for (int i = 0; i < LINES_PER_CALLBACK; i++, dest += SCREEN_W) {
        int row = scanLine + i - Y0;
        if (row < 0 || row >= GAME_H) {
            memset(dest, border_px, SCREEN_W);
        } else {
            memset(dest, border_px, X0);
            memcpy(dest + X0, frame + row * GAME_W, GAME_W);
            memset(dest + X0 + GAME_W, border_px, SCREEN_W - X0 - GAME_W);
        }
    }

    if (scanLine + LINES_PER_CALLBACK >= SCREEN_H) {       /* vsync */
        if (pending >= 0) { shown = pending; pending = -1; render_busy = false; }
        if (emu_task) {
            BaseType_t woken = pdFALSE;
            vTaskNotifyGiveFromISR(emu_task, &woken);
            if (woken) portYIELD_FROM_ISR();
        }
    }
}

static void render_frame(const zaxxon_video_regs *r, uint8_t *fb)
{
    uint8_t line[256];
    for (int y = ZAXXON_VISIBLE_Y0; y <= ZAXXON_VISIBLE_Y1; y++) {
        zaxxon_render_line(G, r, y, line);
        /* board line y becomes one column on the rotated screen (as pc_sim.c) */
        uint8_t *p = fb + ((ZAXXON_VISIBLE_Y1 - y) ^ 2);
        for (int sy = 0; sy < GAME_H; sy++, p += GAME_W)
            *p = pal[line[sy]];
    }
}

static void render_loop(void *)
{
    for (;;) {
        ulTaskNotifyTake(pdTRUE, portMAX_DELAY);
        int64_t t = esp_timer_get_time();
        int back = shown ^ 1;
        render_frame(&snap.regs, gamebuf[back]);
        render_us = (uint32_t)(esp_timer_get_time() - t);
        drawn_frames++;
        pending = back;               /* shown at the next vsync, which also frees us */
    }
}

/* ---------------------------------------------------------------- input */
static bool key(fabgl::VirtualKey vk) { return PS2.keyboard()->isVKDown(vk); }

static void read_input(void)
{
    static bool prev_coin, prev_test, prev_reset;
    fabgl::Keyboard *kb = PS2.keyboard();
    if (!kb || !kb->isKeyboardAvailable()) return;

    uint8_t in = 0;
    if (key(fabgl::VK_LEFT))  in |= IN_LEFT;
    if (key(fabgl::VK_RIGHT)) in |= IN_RIGHT;
    bool up = key(fabgl::VK_UP), down = key(fabgl::VK_DOWN);
    if (ZX_INVERT_Y) { bool t = up; up = down; down = t; }
    if (up)   in |= IN_UP;
    if (down) in |= IN_DOWN;
    if (key(fabgl::VK_SPACE)) in |= IN_FIRE;
    M.sw00 = in;

    uint8_t st = 0;
    if (key(fabgl::VK_1)) st |= IN_START1;
    if (key(fabgl::VK_2)) st |= IN_START2;
    M.sw100 = st;

    bool coin = key(fabgl::VK_5) || key(fabgl::VK_c) || key(fabgl::VK_C);
    if (coin && !prev_coin) zaxxon_insert_coin(&M, 0);
    prev_coin = coin;

    bool test = key(fabgl::VK_F2);
    if (test && !prev_test) zaxxon_service_switch(&M);
    prev_test = test;

    bool reset = key(fabgl::VK_F3);
    if (reset && !prev_reset) { zaxxon_reset(&M); sound_reset(); }
    prev_reset = reset;
}

/* ---------------------------------------------------------- emulation */
static void emu_loop(void *)
{
    for (;;) {
        ulTaskNotifyTake(pdTRUE, pdMS_TO_TICKS(50));   /* vsync */

        /* hand the frame finished in the previous period to the renderer right
           away, so it has a whole period to draw it for the next vsync */
        if (!render_busy) {
            memcpy(snap.videoram, M.videoram, sizeof snap.videoram);
            memcpy(snap.spriteram, M.spriteram, sizeof snap.spriteram);
            zaxxon_video_state(&M, &snap.regs);
            snap.regs.videoram = snap.videoram;
            snap.regs.spriteram = snap.spriteram;
            render_busy = true;
            xTaskNotifyGive(render_task);
        }

        read_input();
        int64_t t = esp_timer_get_time();
        zaxxon_run_frame(&M);
        emu_us = (uint32_t)(esp_timer_get_time() - t);
        emu_frames++;
    }
}

static void *alloc_internal(size_t size, const char *what)
{
    void *p = heap_caps_malloc(size, MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);
    if (!p) {
        Serial.printf("ERROR: no internal RAM for %s (%u bytes)\n", what, (unsigned)size);
        heap_caps_print_heap_info(MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);
        for (;;) delay(1000);
    }
    return p;
}

void setup()
{
#if ZX_SDBOOT
    /* Loaded by ESP-WORKS/ESP32_Bootloader into ota_0: erase otadata so the
     * next power-up starts the bootloader (factory) again, not this app. */
    const esp_partition_t *otadata = esp_partition_find_first(
        ESP_PARTITION_TYPE_DATA, ESP_PARTITION_SUBTYPE_DATA_OTA, NULL);
    if (otadata)
        esp_partition_erase_range(otadata, 0, otadata->size);
#endif
    Serial.begin(115200);
    Serial.println("\nZaxxon for TTGO VGA32");

    /* frame buffers first: the scanline interrupt reads them from internal RAM */
    for (int i = 0; i < 2; i++)
        gamebuf[i] = (uint8_t *)alloc_internal(GAME_W * GAME_H, "a frame buffer");
    /* drivers next, so their own buffers are sure to get internal RAM */
    PS2.begin(fabgl::PS2Preset::KeyboardPort0, fabgl::KbdMode::GenerateVirtualKeys);
    VGA.begin();
    VGA.setScanlinesPerCallBack(LINES_PER_CALLBACK);
    VGA.setDrawScanlineCallback(draw_scanlines);
    VGA.setResolution(VGA_400x300_60Hz);
    border_px = VGA.createRawPixel(RGB222(0, 0, 0));
    memset(gamebuf[0], border_px, GAME_W * GAME_H);
    memset(gamebuf[1], border_px, GAME_W * GAME_H);
    sound_reset();
    sound_init();

    /* tiles and chars are read for every pixel: internal RAM.  The sprites and
       the bg map are read from flash (sprites pre-decoded by make_rom_header.py) */
    G->tiles = (uint8_t (*)[8][4])alloc_internal(ZAXXON_TILES_SIZE, "the tiles");
    G->chars = (uint8_t (*)[8][2])alloc_internal(ZAXXON_CHARS_SIZE, "the characters");
    G->sprites = nullptr;
    zaxxon_gfx_decode(G, rom_tx, rom_bg, rom_spr, rom_map, rom_prom);
    G->sprites = (uint8_t (*)[32][16])rom_sprites_packed;
    for (int i = 0; i < 256; i++) {
        const uint8_t *c = G->palette_rgb[i];
        pal[i] = VGA.createRawPixel(RGB222(c[0] >> 6, c[1] >> 6, c[2] >> 6));
    }

    zaxxon_init(&M, rom_program);
    M.sound_write = sound_write;

    Serial.printf("free internal RAM %u (largest block %u)\n",
                  heap_caps_get_free_size(MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT),
                  heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT));
    Serial.println("keys: arrows = move, SPACE = fire, 5/C = coin, 1/2 = start, F2 = test, F3 = reset");

    xTaskCreatePinnedToCore(render_loop, "render", 4096, nullptr, 5, &render_task, 0);
    xTaskCreatePinnedToCore(emu_loop, "emu", 4096, nullptr, 5, &emu_task, 1);
}

void loop()
{
    static uint32_t last_emu, last_drawn;
    delay(5000);
    uint32_t e = emu_frames, d = drawn_frames;
    Serial.printf("emu %.1f fps (%u us/frame), drawn %.1f fps (%u us/frame)\n",
                  (e - last_emu) / 5.0, (unsigned)emu_us, (d - last_drawn) / 5.0, (unsigned)render_us);
    last_emu = e;
    last_drawn = d;
}
