/* The cart season's league logic on the host (src/cart/season.c, built with CART_HOST_TEST): standings, seeding and
 * the bracket over random results, with the league block from an exported ROM.
 *   cc -O1 -DCART_HOST_TEST -Isrc/cart tools/cart/host_test.c -o build/cart/host_test && build/cart/host_test ROM */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include "season.c"

u8 host_ram[0x800000];
static u8* at(u32 a) { return &host_ram[a - 0x80000000u]; }
u8 rd8(u32 a) { return *at(a); }
void wr8(u32 a, u8 v) { *at(a) = v; }
s32 rd32(u32 a) { u8* p = at(a); return (s32)((u32)p[0] << 24 | (u32)p[1] << 16 | (u32)p[2] << 8 | p[3]); }
void wr32(u32 a, s32 v) { u8* p = at(a); p[0] = (u8)(v >> 24); p[1] = (u8)(v >> 16); p[2] = (u8)(v >> 8); p[3] = (u8)v; }
float rdf(u32 a) { s32 b = rd32(a); float f; memcpy(&f, &b, 4); return f; }
void wrf(u32 a, float f) { s32 b; memcpy(&b, &f, 4); wr32(a, b); }
u32 count_register(void) { return 12345; }
void cs_fix_leaders_a(void) {}
void cs_fix_leaders_b(void) {}
void cs_menu_pos(void) {}
void cs_schedule_column(void) {}
void cs_week_floor(void) {}
void cs_new_season_tail(void) {}
void cs_week_start(void) {}
void cs_vs_round(void) {}
void cs_header_round(void) {}

/* The standard bracket order of `places` (a power of 2): the seed (0-based) at each place, as Export ROM writes
 * CartLeague.line (export_rom.cpp bracket_line): 1 v places, 8 v 9 ... */
static void standard_line(int places, int n, u8* line) {
    int order[CS_FIELD] = {0}, size = 1;
    while (size < places) {
        int next[CS_FIELD];
        for (int i = 0; i < size; i++) { next[2 * i] = order[i]; next[2 * i + 1] = 2 * size - 1 - order[i]; }
        size *= 2;
        for (int i = 0; i < size; i++) order[i] = next[i];
    }
    for (int i = 0; i < places; i++) line[i] = order[i] < n ? (u8)order[i] : 0xFF;
}

/* host_test ROM SEED nfl|cfp|N: Playoffs only (docs/PLAYOFF_MODE.md). A field in the league block (NFL: 14, the
 * season's own re-seeded bracket; cfp = 12; N = a bracket of N, 2-32; Nr re-seeded), a new season at its first round (stubs.S
 * cs_week_start), then each round's games with random scores (no ties), checked: the round sizes, the better seed at
 * home, the byes, and for a bracket that each game pairs the two halves of one block of the standard order among
 * the teams still in (and the CFP's own pairings). Prints the bracket. */
static int playoffs_only(const char* kind, unsigned seed) {
    CartLeague* lg = (CartLeague*)LEAGUE;
    int nfl = strcmp(kind, "nfl") == 0, n = nfl ? 14 : strcmp(kind, "cfp") == 0 ? 12 : atoi(kind);
    int reseed = !nfl && kind[strlen(kind) - 1] == 'r';  /* "24r": re-seeded after each round */
    if (!nfl && (n < 2 || n > CS_FIELD)) { printf("FAIL: a bracket is 2-%d teams\n", CS_FIELD); return 1; }
    int rounds = 0;
    while ((1 << rounds) < n) rounds++;
    int places = 1 << rounds, first = nfl ? WILDCARD : CS_TOTAL_WEEKS - rounds;
    lg->playoffs = nfl ? CS_PLAYOFFS_NFL : CS_PLAYOFFS_BRACKET;
    memset(lg->field, 0xFF, sizeof(lg->field));
    memset(lg->line, 0xFF, sizeof(lg->line));
    /* NFL: AFC seeds 1-7 are slots 0-6, NFC's 16-22; a bracket: seeds 1-N are slots 31, 30, ... */
    for (int i = 0; i < n; i++) lg->field[i] = nfl ? (u8)(i < 7 ? i : 16 + i - 7) : (u8)(31 - i);
    if (!nfl) standard_line(places, n, lg->line);
    lg->first_week = (u8)first;
    lg->field_n = (u8)n;
    lg->reseed = (u8)reseed;
    lg->repeat = 0;
    cs_new_season();
    wr8(REC_WEEK, (u8)first);  /* cs_week_start's store */
    league_index();
    srand(seed);
    static const int nfl_sizes[] = {6, 4, 2, 1};
    int place_of[CS_TEAMS], alive[CS_TEAMS] = {0}, champion = -1;
    for (int p = 0; p < places && !nfl; p++) if (lg->line[p] != 0xFF) { place_of[lg->field[lg->line[p]]] = p; alive[lg->field[lg->line[p]]] = 1; }
    int games_n = 0;
    for (int week = first; week <= SUPER_BOWL; week++) {
        int k = week - first;
        /* re-seeded: the seeds left in order; game j should be the j-th best at home to the j-th worst */
        int by_seed[CS_FIELD], m = 0;
        for (int i = 0; i < n && reseed; i++) if (alive[lg->field[i]]) by_seed[m++] = i + 1;
        Game games[CS_MAX_GAMES];
        int count = games_of(week, games);
        int want = nfl ? nfl_sizes[k] : (places >> (k + 1)) - (k == 0 ? places - n : 0);
        if (count != want) { printf("FAIL: week %d has %d games, not %d\n", week, count, want); return 1; }
        /* the builder's view: its games, the undecided ones, and the first round's byes (the top seeds) */
        u8 out[18 * 6];
        cs_build_week(week, 0x80500000u);
        memcpy(out, at(0x80500000u), sizeof(out));
        int byes = 0;
        for (int i = 0; i < 18; i++) if (out[6 * i + 4] == 0 && out[6 * i + 5] == 0x80 && out[6 * i] != 0xFF) byes++;
        if (!nfl && byes != (k == 0 ? places - n : 0)) { printf("FAIL: week %d lists %d byes\n", week, byes); return 1; }
        printf("%-14s", LEAGUE->week_names[week][0] ? LEAGUE->week_names[week] : "");
        int played_in[CS_TEAMS] = {0};
        for (int g = 0; g < count; g++) {
            int h = rand() % 40, a = rand() % 40;
            if (h == a) h++;
            wr8(REC_RESULTS + (u32)(week * CS_MAX_GAMES + g) * 2, (u8)h);
            wr8(REC_RESULTS + (u32)(week * CS_MAX_GAMES + g) * 2 + 1, (u8)a);
            int fi_h = field_index(games[g].home), fi_a = field_index(games[g].away);
            int sh = nfl ? fi_h % 7 + 1 : fi_h + 1, sa = nfl ? fi_a % 7 + 1 : fi_a + 1;
            if (sh > sa && (!nfl || week != SUPER_BOWL)) { printf("FAIL: the worse seed is home\n"); return 1; }
            if (!nfl) {
                int ph = place_of[games[g].home], pa = place_of[games[g].away];
                int fixed_ok = (ph >> (k + 1)) == (pa >> (k + 1)) && (ph >> k) != (pa >> k), seeded_ok = 0;
                for (int j = 0; j < m / 2; j++) seeded_ok |= by_seed[j] == sh && by_seed[m - 1 - j] == sa;
                if (!alive[games[g].home] || !alive[games[g].away] || !(reseed && k > 0 ? seeded_ok : fixed_ok) ||
                    played_in[games[g].home]++ || played_in[games[g].away]++) {
                    printf("FAIL: week %d game %d isn't the bracket's\n", week, g);
                    return 1;
                }
                if (k == 0 && sh + sa != places + 1) { printf("FAIL: round 1 pairs seeds %d and %d\n", sh, sa); return 1; }
                /* the CFP's 24 (from 2027): 9-16 host 17-24, then 1-8 host; fixed: 1 meets the 16/17 winner */
                if (n == 24 && k == 1 && (sh > 8 || (!reseed && sh == 1 && sa != 16 && sa != 17))) {
                    printf("FAIL: round 2 has seed %d at home to %d\n", sh, sa);
                    return 1;
                }
                if (n == 24 && reseed && k == 1 && sh == 1 && sa != by_seed[m - 1]) { printf("FAIL: 1 doesn't meet the worst seed left\n"); return 1; }
                alive[h > a ? games[g].away : games[g].home] = 0;
            }
            printf(" (%d)%d %d @ (%d)%d %d", sa, games[g].away, a, sh, games[g].home, h);
            champion = h > a ? games[g].home : games[g].away;
            games_n++;
        }
        printf("\n");
        wr8(REC_WEEK, (u8)(week + 1));
    }
    if (!nfl) {
        int left = 0;
        for (int t = 0; t < CS_TEAMS; t++) left += alive[t];
        if (left != 1 || !alive[champion] || games_n != n - 1) { printf("FAIL: %d teams left after %d games\n", left, games_n); return 1; }
        if (n == 12) {  /* the CFP's own: the first round 5v12 6v11 7v10 8v9 (any order), 1 hosts the 8/9 winner */
            Game g0[CS_MAX_GAMES], q[CS_MAX_GAMES];
            int c0 = games_of(first, g0);
            int c1 = games_of(first + 1, q);
            int sum = 0;
            for (int g = 0; g < c0; g++) sum |= 1 << (field_index(g0[g].home) + 1);
            int w89 = -1;
            for (int g = 0; g < c0; g++)
                if (field_index(g0[g].home) == 7) w89 = winner(g0[g], score_home(first, g), score_away(first, g));
            int ok = sum == (1 << 5 | 1 << 6 | 1 << 7 | 1 << 8) && c1 == 4;
            for (int g = 0; g < c1; g++) if (field_index(q[g].home) == 0) ok = ok && q[g].away == w89;
            if (!ok) { printf("FAIL: not the CFP's bracket\n"); return 1; }
        }
    }
    printf("champion: slot %d\n", champion);
    return 0;
}

int main(int argc, char** argv) {
    FILE* f = fopen(argv[1], "rb");
    fseek(f, 0, SEEK_END);
    long n = ftell(f);
    u8* rom = malloc((size_t)n);
    fseek(f, 0, SEEK_SET);
    fread(rom, 1, (size_t)n, f);
    long found = -1;
    for (long i = 0; i + 0x600 < n; i += 16)
        if (rom[i + 0x40] == 0x42 && rom[i + 0x41] == 0x5A && rom[i + 0x42] == 0x4C && rom[i + 0x43] == 0x47) found = i;
    if (found < 0) { puts("no league block"); return 1; }
    /* host is little endian: the league block is bytes only, except magic/team_table (unused here) */
    memcpy(at(CS_LEAGUE), rom + found + 0x40, sizeof(CartLeague));
    if (argc > 3) return playoffs_only(argv[3], argc > 2 ? (unsigned)atoi(argv[2]) : 7);
    cs_new_season();
    league_index();
    clock_t t0 = clock();
    u8 out[0x28 * 4];
    for (int d = 0; d < 8; d++) {
        cs_standings(0x80500000u, d);
        memcpy(out, at(0x80500000u), sizeof(out));
        printf("div %d:", d);
        for (int i = 0; i < 4; i++) printf(" %2d", out[0x28 * i]);
        printf("\n");
    }
    printf("empty standings: %.3f s\n", (double)(clock() - t0) / CLOCKS_PER_SEC);
    srand(argc > 2 ? (unsigned)atoi(argv[2]) : 7);
    for (int w = 0; w < CS_REGULAR_WEEKS; w++)
        for (int g = 0; g < LEAGUE->games[w]; g++) {
            wr8(REC_RESULTS + (u32)(w * CS_MAX_GAMES + g) * 2, (u8)(rand() % 40));
            wr8(REC_RESULTS + (u32)(w * CS_MAX_GAMES + g) * 2 + 1, (u8)(rand() % 40));
        }
    FILE* rf = fopen("build/cart/results.bin", "wb");
    fwrite(at(REC_RESULTS), 1, CS_TOTAL_WEEKS * CS_MAX_GAMES * 2, rf);
    fwrite(LEAGUE, 1, sizeof(CartLeague), rf);
    fclose(rf);
    t0 = clock();
    for (int d = 0; d < 8; d++) {
        cs_standings(0x80500000u, d);
        memcpy(out, at(0x80500000u), sizeof(out));
        printf("div %d:", d);
        for (int i = 0; i < 4; i++) printf(" %2d %d-%d", out[0x28 * i], out[0x28 * i + 1], out[0x28 * i + 2]);
        printf("\n");
    }
    seed_playoffs();
    for (int c = 0; c < 2; c++) { printf("seeds %d:", c); for (int i = 0; i < 7; i++) printf(" %d", seed_at(c, i)); printf("\n"); }
    printf("full season: %.3f s\n", (double)(clock() - t0) / CLOCKS_PER_SEC);
    return 0;
}
