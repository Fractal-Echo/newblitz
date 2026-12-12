// Co-op Season (docs/COOP_SEASON.md; the switch found by velvetkayak4821, newblitz PR #3): Settings → Season → Co-op
// Season, off by default. On, a Season game with a second controller connected opens the game's own Controller
// Select first, and a controller that isn't playing can press START during the game to join, as in Arcade; both only
// onto the player's team (the game's left side), so two humans at most and the CPU's side stays closed. Off, Season is
// exactly as before. Export → Co-op Season puts the same on a cart (export_rom.cpp, tools/rom_picker/coop.asm).
//
// The game already has all of it; Season just never asks:
//  - Controller Select (main 0x80265150) runs inside the season's own match setup (main 0x8026376C, hooked at
//    0x802637AC, before it swaps the player's controller into slot 0), so the game is still Season's: its driver
//    records the result, stats and injuries as always. Its result (humans 0x802EA418, the slot table 0x8002AD94) is
//    kept and, after the setup has written its own (1, player 1 in slot 0), put back at 0x802637E0.
//  - Its per-controller process (0x80265BBC) moves an icon left (position 0), to the middle (1, not playing) or right
//    (2); at 0x80266094 it adds 1 for a right move: from the middle that becomes 0 here, so the CPU's side can't be
//    taken.
//  - Arcade's join: main 0x80249840(1) gives each slot a START handler, the pause (0x802495BC) to a human's and the
//    join (0x802496DC) to the others; the join, in a game, starts 0x8026646C (Controller Select over the game, the
//    icons where they were). Season stops both where the mode's player count (0x8025A26C) is 3: at 0x80249928 (it
//    gives the others a do-nothing handler, 0x80249838) and at 0x802497CC in the join. Both are let through here, and
//    the setup leaves Controller Select's state as if it had run with player 1 alone on the left, since Season never
//    ran it.
#if BLITZ_MODERN
#include <atomic>
#include <cstdio>
#include <cstdlib>
#include <string>
#include <variant>

#include "recomp.h"
#include "recompui/config.h"
#include "season_coop.h"

extern "C" uint32_t blitz_savestate_restores(void);  // savestate.cpp

namespace blitz {
    bool original_game();          // adv_mode.cpp: Original 1999
    bool port_connected(int port);  // controllers.cpp
    bool autopilot_driving();       // autopilot.cpp
    void post_status(const std::string& msg);  // notices.cpp: a toast
    void coop_drop_tick(uint8_t* rdram, recomp_context* ctx);
    void join_watch_tick(uint8_t* rdram);

    // The setting (season_settings.cpp). BLITZ_SEASON_COOP=1 or 0 overrides it, for tests.
    bool season_coop_on() {
        if (const char* e = getenv("BLITZ_SEASON_COOP"); e && (*e == '0' || *e == '1')) return *e == '1';
        try {
            return std::get<bool>(recompui::config::get_config("season").get_option_value("season_coop"));
        }
        catch (...) {
            return false;
        }
    }
}

extern "C" {
    void func_80265150(uint8_t* rdram, recomp_context* ctx);  // Controller Select: v0 1 go, -1 back
    void func_80261EBC(uint8_t* rdram, recomp_context* ctx);  // the shutters, made closed (create_plates), as Arcade first
    void func_8025A3EC(uint8_t* rdram, recomp_context* ctx);  // what Arcade does after it
    void func_80248F58(uint8_t* rdram, recomp_context* ctx);  // the clean slate the setup had made
    void func_80261CB4(uint8_t* rdram, recomp_context* ctx);  // close the shutters (transit 0x80262154) and wait
    void func_802741B0(uint8_t* rdram, recomp_context* ctx);  // drawing on (a0 1) or off (0)
    void func_80249840(uint8_t* rdram, recomp_context* ctx);  // each slot's START handler: pause a human's, join the rest
}

namespace {
    using blitz::coop::ports;
    constexpr uint32_t game_mode = 0x8028B998;    // 2 Season
    constexpr uint32_t rec_week = 0x802EF6F1;     // the season record's week (0-based)
    constexpr uint32_t game_state = 0x802EA420;    // 2 in a game
    constexpr uint32_t play_phase = 0x802EA4A8;    // 1 at the line, 2 live, 3 after the whistle
    constexpr uint32_t start_handlers = 0x80282778;  // 1 while each slot has its START handler (0 during a join)
    constexpr uint32_t record0 = 0x802D1590, record_size = 0xB98, record_slot = 0xB20, records = 14;  // -1: the CPU's
    constexpr uint32_t humans_copy = 0x802E94E8;   // Controller Select writes both
    constexpr uint32_t humans = 0x802EA418, four_player = 0x80283BE8, slot_table = 0x8002AD94;
    // The shutters (the arcade source's plates_on and plate_obj[4]): 0 open, 1 closing, 2 closed, 3 opening.
    constexpr uint32_t plates_on = 0x8028BF50;
    constexpr int32_t plates_closed = 2;
    constexpr uint32_t cs_taken = 0x8029429C, cs_port_in_slot = 0x802942A0, cs_position = 0x802942B0;  // mask, [4], [4]

    gpr guest(uint32_t a) { return (gpr)(int32_t)a; }

    bool season_game(uint8_t* rdram) {
        return MEM_W(0, guest(game_mode)) == 2 && !blitz::original_game() && blitz::season_coop_on();
    }

    bool second_controller() {
        for (int p = 1; p < ports; p++) {
            if (blitz::port_connected(p)) return true;
        }
        return false;
    }

    struct CsResult {
        bool ran = false;
        int32_t humans = 0;
        int32_t table[ports] = {0, 1, 2, 3};
    } cs_result;                    // game thread
    std::atomic<bool> cs_active{false};
}

// main 0x802637AC: before the setup puts the player's controller in slot 0.
extern "C" void blitz_season_cs(uint8_t* rdram, recomp_context* ctx) {
    cs_result = CsResult{};
    if (!season_game(rdram) || !second_controller()) return;
    recomp_context saved = *ctx;
    fprintf(stderr, "[coop] Controller Select for this Season game (the CPU's side closed)\n");
    cs_active = true;
    func_80261EBC(rdram, ctx);
    func_80265150(rdram, ctx);
    const int32_t r = (int32_t)ctx->r2;
    cs_active = false;
    CsResult res;
    res.humans = MEM_W(0, guest(humans));
    for (int i = 0; i < ports; i++) res.table[i] = MEM_W(0, guest(slot_table + 4 * (uint32_t)i));
    // Close the shutters over Controller Select: the setup had them closed (0x8026378C) and what follows counts on
    // it. Go leaves them open (Arcade's team select comes next), and then the VS screen's open (0x8024C91C) skips its
    // fresh closed plates, the game's close at load opens them instead, and its open at the first play closes them
    // over the kickoff (the team's double shutters, 2026-12-12). Drawing on for it, then off as Controller Select left it.
    if (MEM_W(0, guest(plates_on)) != plates_closed) {
        ctx->r4 = 1;
        func_802741B0(rdram, ctx);
        func_80261CB4(rdram, ctx);
        ctx->r4 = 0;
        func_802741B0(rdram, ctx);
    }
    func_8025A3EC(rdram, ctx);
    func_80248F58(rdram, ctx);
    *ctx = saved;
    // Go with somebody on the left only (the right was closed); Back, or anything else, plays one player as before.
    res.ran = blitz::coop::cs_go(r, res.humans, res.table);
    fprintf(stderr, "[coop] Controller Select: %s (humans %X, slots %d %d %d %d)\n", res.ran ? "go" : "one player as before",
            res.humans, res.table[0], res.table[1], res.table[2], res.table[3]);
    if (res.ran) cs_result = res;
}

// main 0x80249928 and 0x802497CC: v0 is the mode's player count, 3 for Season; 0 lets the join through.
extern "C" void blitz_season_join(uint8_t* rdram, recomp_context* ctx) {
    if ((int32_t)ctx->r2 == 3 && season_game(rdram)) ctx->r2 = 0;
}

// Controller Select's icon process at 0x80266094 (addu s2, s2, v0: a right move, v0 = s2 < 2): not past the middle.
extern "C" void blitz_season_cs_move(uint8_t* rdram, recomp_context* ctx) {
    if (cs_active.load() || season_game(rdram)) ctx->r2 = blitz::coop::right_step((int32_t)ctx->r18, true);
}

// The dispatcher's loop head (savestate.cpp's blitz_savestate_tick), so between processes on the game thread: a
// player who joined a Co-op Season game and whose controller has gone (port_connected, as controllers.cpp's reconcile
// left it) drops out, as if he had never joined: his human bit off (and its copy), Controller Select's state with his
// controller back in the middle, and the START handlers dealt again (0x80249840(1), as the join does at its end), so
// his slot shows PRESS START and takes a START join again. Not while a play is live (the whistle first), nor during a
// join's Controller Select (its handlers are off then). The men he ran go back to the CPU at once (their controlling
// slot -1, as the CPU's are). Never slot 0, the Season's own player, and never the last human. Arcade keeps a player
// whose controller went (the game's own behaviour, untouched).
void blitz::coop_drop_tick(uint8_t* rdram, recomp_context* ctx) {
    if (MEM_W(0, guest(game_mode)) != 2 || MEM_W(0, guest(game_state)) != 2) return;
    if (MEM_W(0, guest(start_handlers)) != 1 || MEM_W(0, guest(play_phase)) == 2) return;
    if (!season_game(rdram)) return;
    int32_t h = MEM_W(0, guest(humans));
    for (int slot = 1; slot < ports; slot++) {
        const uint32_t bit = 1u << slot;
        if (!(h & bit) || (h & ~bit) == 0) continue;
        const int32_t port = MEM_W(0, guest(cs_port_in_slot + 4 * (uint32_t)slot));
        if (port <= 0 || port >= ports || blitz::port_connected(port)) continue;
        h &= ~bit;
        MEM_W(0, guest(humans)) = h;
        MEM_W(0, guest(humans_copy)) = h;
        MEM_W(0, guest(cs_taken)) = MEM_W(0, guest(cs_taken)) & ~(int32_t)bit;
        MEM_W(0, guest(cs_port_in_slot + 4 * (uint32_t)slot)) = -1;
        MEM_W(0, guest(cs_position + 4 * (uint32_t)port)) = 1;
        int men = 0;
        for (uint32_t i = 0; i < records; i++) {
            const gpr a = guest(record0 + i * record_size + record_slot);
            if (MEM_W(0, a) == slot) {
                MEM_W(0, a) = -1;
                men++;
            }
        }
        recomp_context saved = *ctx;
        ctx->r4 = 1;
        func_80249840(rdram, ctx);
        *ctx = saved;
        fprintf(stderr, "[coop] player %d's controller is gone: slot %d drops out (humans %X, %d man back to the CPU)\n",
                port + 1, slot + 1, (int)h, men);
    }
}

// The dispatcher's loop head too: a player who joins during a game (START, then Controller Select over the game: Arcade's
// join, and Co-op Season's, which is the same code let through) is logged, and told by a toast that his man comes at the
// next play. The join sets his human bit when Controller Select closes, mid-play (START only opens it while the ball is
// live), but the game hands each human his man as the next play lines up: the rest of the play he joined in is the CPU's
// (the team's two-DualSense test, 2026-12-12: "they don't really join until the next play"; tools/coop_season_test.sh checks
// both halves). A join is a human bit gained across a stretch with the START handlers off (0x80282778 0: the join's
// Controller Select; it deals them again as it ends); the hot drop, Autopilot and a game's own setup change the bits with
// the handlers on, and a load (any restore) starts the watch over.
void blitz::join_watch_tick(uint8_t* rdram) {
    static int32_t base = -1;     // the human bits as last seen with the handlers on (-1: not yet in this game)
    static bool joining = false;  // the handlers were off since
    static uint32_t restores = 0;
    const uint32_t r = blitz_savestate_restores();
    if (MEM_W(0, guest(game_state)) != 2 || r != restores) {
        restores = r;
        base = -1;
        joining = false;
        return;
    }
    if (MEM_W(0, guest(start_handlers)) != 1) {
        if (base >= 0) joining = true;
        return;
    }
    const int32_t h = MEM_W(0, guest(humans));
    const int32_t gained = base >= 0 && joining ? h & ~base : 0;
    base = h;
    joining = false;
    if (gained == 0 || blitz::autopilot_driving()) return;
    const int32_t mode = MEM_W(0, guest(game_mode));
    for (int slot = 0; slot < ports; slot++) {
        if (!(gained & (1 << slot))) continue;
        const int32_t port = MEM_W(0, guest(cs_port_in_slot + 4 * (uint32_t)slot));
        fprintf(stderr, "[coop] player %d joins (controller %d, %s): humans %X; his man comes at the next play\n", slot + 1, port + 1,
                mode == 2 ? "Season" : mode == 1 ? "Tournament" : "Arcade", (int)h);
        blitz::post_status("Player " + std::to_string(slot + 1) + " is in: you'll get your player from the next play");
    }
}

// main 0x802637E0: the setup has written humans = 1 with the player's controller in slot 0.
extern "C" void blitz_season_coop(uint8_t* rdram, recomp_context* ctx) {
    (void)ctx;
    if (cs_result.ran) {  // Controller Select's choice, over the setup's player 1 in slot 0
        const CsResult r = cs_result;
        cs_result = CsResult{};
        for (int i = 0; i < ports; i++) MEM_W(0, guest(slot_table + 4 * (uint32_t)i)) = r.table[i];
        MEM_W(0, guest(four_player)) = blitz::coop::four_players;
        MEM_W(0, guest(humans)) = r.humans;
        fprintf(stderr, "[coop] week %d: Controller Select's sides (humans %X, four players %d, slots %d %d %d %d)\n",
                (uint8_t)MEM_B(0, guest(rec_week)) + 1, (int)MEM_W(0, guest(humans)), (int)MEM_W(0, guest(four_player)),
                r.table[0], r.table[1], r.table[2], r.table[3]);
        return;
    }
    if (!season_game(rdram)) return;
    // The join's Controller Select starts from the setup's player 1 alone on the left: the port the setup has just
    // written to the table's first word (0x802637C4: 0x80000D0C(0, s0)).
    const int32_t p1 = MEM_W(0, guest(slot_table));
    if (p1 < 0 || p1 >= ports) return;
    for (int i = 0; i < ports; i++) {
        MEM_W(0, guest(cs_position + 4 * (uint32_t)i)) = i == p1 ? 0 : 1;
        MEM_W(0, guest(cs_port_in_slot + 4 * (uint32_t)i)) = i == 0 ? p1 : -1;
    }
    MEM_W(0, guest(cs_taken)) = 1;
}
#endif
