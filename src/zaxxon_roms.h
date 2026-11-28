/* ROM images in flash, generated into zaxxon_roms.c by tools/make_rom_header.py */
#ifndef ZAXXON_ROMS_H
#define ZAXXON_ROMS_H
#include <stdint.h>
#ifdef __cplusplus
extern "C" {
#endif
extern const uint8_t rom_program[0x5000];  /* rom3d + rom2d + rom1d */
extern const uint8_t rom_tx[0x1000];       /* rom14 + rom15 */
extern const uint8_t rom_bg[0x6000];       /* rom6 + rom5 + rom4 */
extern const uint8_t rom_spr[0x6000];      /* rom11 + rom12 + rom13 */
extern const uint8_t rom_map[0x8000];      /* rom8 + rom7 + rom10 + rom9 */
extern const uint8_t rom_prom[0x200];      /* mro16 + u72 */
extern const uint8_t rom_sprites_packed[0x8000];  /* decoded sprites, ZAXXON_SPRITES_SIZE */
#ifdef __cplusplus
}
#endif
#endif
