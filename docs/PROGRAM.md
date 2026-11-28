# Zaxxon program structure

How the 20 KB main program in `disasm/zaxxon.asm` is organised.  Addresses are
CPU addresses; names are the labels used in the listing.  Names followed by
`(?)` are educated guesses from reading the code.

## 1. Big picture

```
 RESET 0000 ─► cold_start 0189 ─► clear RAM/VRAM/sprites, init 8255, enable IRQ
                                     │
                                     ▼
            ┌──────── main_loop 01F4 (background, never returns) ─────────┐
            │  run_task: execute queued (command,param) pairs            │
            │  blink "1UP/2UP", check bonus life                          │
            │  wait for next VBLANK (frame_count changes)                 │
            │  in game: draw_altimeter                                    │
            └─────────────────────────────────────────────────────────────┘

 VBLANK ─► RST 38 irq_vblank 0038 (all game logic, once per frame)
             INTON=0, sprite_buf 6900 → SPRITERAM A000 (DMA by LDIR)
             read controls → input 600E, random, coins → CMD_COIN task
             coin counters, sound_update (8255)
             main_mode 6005 → jump table 00EE:
                 0 mode0_power_on   06CC   default scores/high-score table
                 1 mode1_attract    07C0   attract + demo (sub_state 600A)
                 2 mode2_wait_start 083B   "PUSH START" with credits
                 3 mode3_game       0908   the game     (sub_state 600A)
             INTON=1, RETI

 NMI ─► 0066 ─► test_mode 4A82
```

The program is a classic early-80s Sega design: **everything that has to be
on time runs inside the VBLANK interrupt**, while slow screen updates (text,
score, credits, lives) are posted as *tasks* into a ring buffer and done by
the main loop in the remaining CPU time.

## 2. RST helpers

| RST | label | behaviour |
|---|---|---|
| 08 | `rst08_ret_if_demo` | if `demo_mode` bit0 = 1 return from the **caller** (no score / sound in the demo) |
| 10 | `rst10_ret_if_ship_dead` | return from the caller if `ship_state` (6407) = 1 (ship destroyed) |
| 18 | `rst18_wait_t9` | `dec timer9`; return from the caller until it reaches 0 |
| 20 | `rst20_wait_t8_t9` | `dec timer8`; when 0 continue as RST 18 (16-bit delay) |
| 28 | `rst28_jump_table` | `A` = index, the word table follows the RST opcode; never returns to it |
| 38 | `irq_vblank` | VBLANK interrupt |

`jump_table_de` (002A) is RST 28 with `E = 2*index` already set; it is called
as `call 0x002a` followed by an inline table (used by the task dispatcher).

These "return from caller" helpers are the main thing to watch when you
translate the code to C: `rst 0x08` at the top of a routine means
`if (demo_mode & 1) return;`.

## 3. Task queue

`queue_task` (004F) stores `D = command, E = parameter` into the 64-byte ring
at `taskq` (60C0-60FF, FF = free; pointers `taskq_head` 6030 / `taskq_tail`
6031).  `run_task` (0228) pops one entry and dispatches through `tbl_0241`:

| D | label | what it does |
|---|---|---|
| 0 `CMD_ADD_SCORE` | `task_add_score` 02B0 | add score_values[E] (BCD) to the current player, update high score |
| 1 `CMD_CLEAR_SCORE` | `task_clear_score` 0350 | E = 0 P1, 1 P2, 2 HI, 3 all |
| 2 `CMD_DRAW_SCORE` | `task_draw_score` 0377 | E = 0 P1, 1 P2, 2 HI, 3 all |
| 3 `CMD_TEXT` | `print_string` 0393 | print string E (bit 7 = erase) |
| 4 `CMD_DRAW_CREDITS` | `task_draw_credits` 05E4 | "CREDIT nn" |
| 5 `CMD_COIN` | `task_coin` 05FA | E bit 7 coin A, bit 6 coin B, else service: add credits |
| 6 `CMD_DRAW_LIVES` | `task_draw_lives` 0670 | reserve ships |
| 7 `CMD_DRAW_ENEMY_PLANES` | `task_draw_enemy_planes` 06A3 | "ENEMY PLANE =nn" |
| 8 `CMD_DRAW_GAUGE` | `task_draw_gauge` 3602 | fuel bar, E = fuel |

In the listing these show up as `ld de,CMD_TEXT*256+0x03` / `call queue_task`
with the string text in the comment.

## 4. Text strings

`print_string` takes a string number; `tbl_03bb` (36 entries) points to records
of `dw screen_address` + character codes + `0x3F`.  Six entries point into RAM
(6100-6169): the high score table lines, which are built at power-up from the
default table at `d_0742` (6 × 21 bytes; default top score 8900).  Character
codes: see HARDWARE.md §5.2.

## 5. Game state machines

`main_mode` (6005) selects the mode, `sub_state` (600A) the step inside it.

**Attract (`mode1_attract`, table 07CB)** – `attract_s0_title` (texts, high
scores), `attract_s1_init_demo`, then the same round-setup states the game uses
(099D, 0A07, 4269, 428E, 4307), `attract_s7_demo_play` (4085) which runs
`game_frame_demo` = `demo_input` (3FFE, fake joystick from tables) +
`game_frame`.  Any credit (07C3) jumps to mode 2.

**Game (`mode3_game`, `tbl_game_states` 090C)** – note the table overlaps the
code at 090E, slots 1-5 are unused.

| state | label | role |
|---|---|---|
| 0 | `game_s0_start_player` | load the player block, "PLAYER <I>" |
| 6 | `game_s6_wait` | wait |
| 7 | `game_s7_init_round` | clear 6200-63FF, init variables (09E9) |
| 8 | `game_s8_draw_hud` | draw borders / HUD, fuel gauge full |
| 9 | `game_s9_clear_objects` | clear object table 6400-67FF |
| 10 | `game_s10` | (?) used when resuming after a lost ship |
| 11 | `game_s11` | (?) |
| 12 | `game_frame` (0AD6) | **playing**: one frame of game logic |
| 13 | `game_s13` | (?) |
| 16 | `game_s16_ship_destroyed` | explosion / wait after the ship was destroyed |
| 14 | `game_s14_round_clear` | "CONGRATULATIONS !" (?) |
| 15 | `game_s15_next_round` | next round: `round`+1, enemy plane count from table 28EA |
| 17 | `game_s17_ship_lost` | lives−1, save player block, game over / next player |
| 18 | `game_s18_game_over` | "GAME OVER" |
| 20 | `game_s20_switch_player` | swap players, flip screen for cocktail |
| 21 | `game_s21_hiscore_check` | |
| 22 | `game_s22_hiscore_entry` | initials entry with the joystick, timer |
| 23 | `game_s23_hiscore_done` | |

## 6. One game frame (`game_frame`, 0AD6)

```
sub_36ce  player_ship_update        bg scroll → FFF8, ship state machine (6407)
sub_38d1  player_objects_update     (?)
sub_39b0  player_shots_update       fire button → shot objects 6420-649F
sub_1a26  enemies_update            planes, guns, fuel tanks, radars (66E0..)
sub_32d3  obj_section1_update       (?) objects 64E0/66E0 (section type 1)
sub_28f1  obj_6780_update           (?)
sub_2a8e  obj_67c0_update           (?)
sub_349a  fuel_update               fuel 62B1 decreases; 0 → ship crashes
sub_0e74  ground_missiles_update    objects 64E0.. (section types 2,3,6,7)
sub_0fc7  force_fields_update       objects 64A0/64C0
sub_1097  enemy_shells_update       objects 6660..
sub_2e72  section5_update           (?) last section of a round
sub_3ca1  scroll_update             (?) bg_scroll 62B4
sub_3a2e  obj_66c0_update           (?)
sub_11a8  collision_update          hit tests via collide_test_a/b (171B/179F)
sub_3359  ship_shadow_update        object 67A0
jp 1989   build_sprite_list         active objects → sprite_buf 6900
```

Many handlers start with `ld c,mask / call ret_if_section_not` (19BC): the
handler only runs if bit *(type-1)* of the mask is set for the current section
type.  A round is a list of 15 section types copied from 08DA to
`section_list` (6071): `01 07 02 06 01 01 03 01 01 08 04 01 01 01 05`, and
`section` (6070) is the position in it.

## 7. Objects

RAM 6400-67DF is an array of 31 objects × 32 bytes (6400 = player ship).
`build_sprite_list` copies bytes +2..+5 of every object with bit 0 of +0 set
into the sprite buffer slot given by +1.  Known fields:

| offset | meaning |
|---|---|
| +0 | flags, bit 0 = active |
| +1 | sprite slot (offset in 6900) |
| +2..+5 | sprite Y, code/flip, colour, X (as in sprite RAM) |
| +6 | altitude band / depth (?) |
| +7 | state (dispatched with RST 28) |
| +8..+11 | position (loaded into DE'/HL' by `obj_load_pos` 1BB6) |
| +16, +17 | (B, C in `obj_load_pos`) |
| +24 | hit-box / type (?) |
| +30, +31 | pointer (collision data) |

Object groups – identified by running the game in `port/` and recording the
sprite codes each slot uses (sprite numbers as in `gfx/sprites.png`):

| slots | RAM name | sprites seen | what | handler |
|---|---|---|---|---|
| 6400 | `objects` | 0-11 | player ship | `player_ship_update` 36CE |
| 6420-6460 | `player_shots` | 12-15, 50/51 | player shots + hit sparks | `player_shots_update` 39B0 |
| 64A0-64C0 | `obj_force_fields` | 32 | electric force fields | `force_fields_update` 0FC7 |
| 64E0-6540 | `obj_gnd_missiles` | 27/28, 44-47 | surface-to-air missiles | `ground_missiles_update` 0E74 |
| 6560-65A0 | `obj_walls` | 33/34 | brick walls | (collision code 13E7) |
| 65E0-6640 | `obj_debris` | 29/30, 33/34, 40 | smoke / debris | |
| 6660-66A0 | `obj_shells` | 40 | enemy gun shells | `enemy_shells_update` 1097 |
| 66C0 | `obj_66c0` | 35/36, 48/49, 62 | gun turret + "500" | `obj_66c0_update` 3A2E |
| 66E0-6780 | `obj_enemies` | 16-23, 35-39, 41-45 | enemy planes, guns, fuel tanks (37), radar (38), parked planes (39) | `enemies_update` 1A26 |
| 67A0 | `obj_shadow` | 24, 2/3 | player ship shadow | `ship_shadow_update` 3359 |
| 67C0 | `obj_67c0` | 25/26, 31, 42-44 | missile / target marker | `obj_67c0_update` 2A8E |

Sprites 52-60 are the Zaxxon robot / space satellite parts, 61-63 the
"200 / 500 / 1000" bonus sprites.

## 8. Scoring

`score_values` (6240, 11 × 3-byte BCD) is copied from 02FD at the start of a
round: 0, 50, 100, 150, 200, 300, 500, 100, 200, 500, 1000; `init_score_table`
then adds 50 per round to the first seven entries.  Bonus life: `check_bonus_life`
(028E) compares the score's ten-thousands byte with `bonus_setting`.
Scores are 3-byte little-endian BCD: `score_p1` 6032, `score_p2` 6035,
`hiscore` 6038.

## 9. Test mode (4A82-4FFF)

Entered by NMI.  Uses its own RAM layout (6001 = menu state).  Order: RAM test
(no stack, return through IY), ROM checksum test (the 16-bit sums of the three
8 KB blocks are stored at 4FFA: 1AAC 22DE 21DD), then input / dip switch /
output tests stepped with START 1.  Strings at 4F58 ("RAM TEST", "ROM TEST", ...).

## 10. Interesting details

* Table at 090C overlaps the subroutine at 090E (space-saving trick).
* 4AA1: `ld b,3` / ... / `djnz 4AA2` jumps into the operand byte of `ld b,3`
  (overlapping opcodes) – the only instruction the static tracer cannot list
  normally; it was confirmed by running the code.
* Several bytes of dead code are left in the ROM (0C72, 12B8, 256C, 4931) and
  three NOPs at 0223 where a call was patched out.
