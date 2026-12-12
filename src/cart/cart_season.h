/* Advanced season on the cart (src/cart/season.c): 32 teams in 8 divisions of 4, the pack's 18-week schedule, NFL
 * tiebreakers and 7-team playoffs, run on the N64 from the default heap's old top (0x800E4700, any N64). Shared with Export ROM
 * (src/game/export_rom.cpp), which fills the league block in the built code before it goes into the ROM. */
#ifndef CART_SEASON_H
#define CART_SEASON_H
#include <stdint.h>

#define CS_TEAMS 32
#define CS_DIVISIONS 8
#define CS_DIVISION_SIZE 4
#define CS_REGULAR_WEEKS 18
#define CS_TOTAL_WEEKS 22
#define CS_MAX_GAMES 16
#define CS_SEEDS 7
#define CS_BOOT_PATCHES 16
#define CS_FIELD 32      /* a bracket's most seeds: 5 rounds (weeks 17-21) */

#define CS_BASE 0x800E4700u      /* where the boot loader puts the code (engine32_layout.h cart::season) */
#define CS_LEAGUE 0x800E4740u    /* CartLeague at Lite: Season's base + 0x40 (the host test's; Full's is at 0x80400040, so the
                                  * engine reads it through season.c's cs_league_space, never this) */
#define CS_LEAGUE_MAGIC 0x425A4C47u  /* "BZLG" */

typedef struct {
    uint32_t magic;                                       /* CS_LEAGUE_MAGIC once filled */
    uint32_t team_table;                                  /* the 32-team records (cpu skill at +0x0C, 0x64 each) */
    uint8_t members[CS_DIVISIONS][CS_DIVISION_SIZE];      /* team slots: AFC East, North, South, West, then the NFC's */
    uint8_t games[CS_REGULAR_WEEKS];                      /* games per regular week */
    uint8_t pad[2];
    uint8_t schedule[CS_REGULAR_WEEKS][CS_MAX_GAMES][2];  /* {away, home} */
    char div_names[CS_DIVISIONS][12];                     /* "EAST", ... */
    char week_names[CS_TOTAL_WEEKS][14];                  /* "Week 1" .. "SuperBowl" */
    /* Playoffs only (docs/PLAYOFF_MODE.md): every new season starts at the playoffs with this field. In the league
     * block's spare room (cs_league_space is 0x5C0), so it costs no code room. */
    uint8_t playoffs;                                     /* CS_PLAYOFFS_* */
    uint8_t field[CS_FIELD];                              /* the seeds' slots: NFL [conference][7]; a bracket 1..N */
    uint8_t line[CS_FIELD];                               /* a bracket: the seed (0-based) at each place of the
                                                           * standard bracket order, 0xFF a bye (the export's) */
    uint8_t first_week;                                   /* New Season's week: 0, or the first round's (17..21:
                                                           * a bracket of 2^(22 - first_week) places) */
    uint8_t field_n;                                      /* a bracket: its seeds */
    /* What a league pak's playoff cart changes in main at boot (the export fills them; cart_init applies them once
     * the season is in, so a Full cart without an Expansion Pak, which doesn't load it, keeps the game's own main
     * menu). */
    uint8_t boot_count;                                   /* entries in boot */
    char vs_names[5][24];                                 /* the VS banner's line for weeks 17-21 (stubs.S
                                                           * cs_vs_round): a printf format, "\x1b%dj\x1b%dc" then the
                                                           * round's name */
    uint32_t boot[CS_BOOT_PATCHES][3];                    /* {address, old word, new word} (season.c apply) */
    uint8_t repeat;                /* 0x58C a league's teams through the 32 slots: their count (New Season takes a
                                    * team's own, highest slot, as the field names it); 0 the NFL's */
    uint8_t reseed;                /* a bracket: after each round the best seed left hosts the worst ("single<N>r") */
} CartLeague;

#define CS_PLAYOFFS_OFF 0
#define CS_PLAYOFFS_NFL 1  /* two conferences of 7, the top seed rests, re-seeded (the season's own bracket) */
#define CS_PLAYOFFS_BRACKET 2  /* one field of 2-32, single elimination in the standard bracket order (1 v 16, 8 v
                                * 9, ...), the top seeds' first opponents byes, the better seed at home (the CFP's
                                * 12: 5v12 6v11 7v10 8v9, then 1-4 host the winners); fixed, or re-seeded (reseed) */

#endif
