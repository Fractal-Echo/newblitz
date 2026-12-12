// Co-op Season (docs/COOP_SEASON.md): a second player on the player's team in a Season game, through the game's own
// Controller Select (before the game, or START to join during it). The rules worked out here without the game
// (tests/season_coop_test.cpp), used by season_coop.cpp; the cart's stubs (tools/rom_picker/coop.asm) do the same.
//
//   0x802EA418  a bit per player slot with a human: slots 0-1 the left team, 2-3 the right (a Season game: 1)
//   0x80283BE8  four players: slots 0-1 side 0, 2-3 side 1 (main's initialised data, 1 in the retail ROM; no code
//               writes it, so it is 1 in every game: written anyway, as the hardware test did)
//   0x8002AD94  the slot table, a word per slot or controller (a permutation of 0-3). A Season game's setup (main
//               0x8026376C) writes player 1's controller to its first word.
//   0x802942B0  Controller Select: each controller's position, 0 left, 1 middle (not playing), 2 right
//
// The player's team is always the left side in a Season game (ovl_b 802FD094 puts it in side 0), so co-op is slots 0
// and 1: human bits 3. Found by velvetkayak4821, who proved 1 and 3 on real hardware (blitzrecomp/newblitz #3).
#pragma once
#include <cstdint>

namespace blitz::coop {
    constexpr int ports = 4;
    constexpr int32_t humans_solo = 1;   // what the game writes: slot 0
    constexpr int32_t humans_coop = 3;   // slots 0 and 1, both the left team
    constexpr int32_t four_players = 1;

    // True when the table is a permutation of 0..3.
    inline bool is_permutation(const int32_t table[ports]) {
        bool seen[ports] = {};
        for (int p = 0; p < ports; p++) {
            if (table[p] < 0 || table[p] >= ports || seen[table[p]]) return false;
            seen[table[p]] = true;
        }
        return true;
    }

    // Controller Select's result is kept for the Season game: "go" (1) with somebody on the left and nobody on the
    // right. Back (-1), or anything else, plays one player as before.
    inline bool cs_go(int32_t result, int32_t humans, const int32_t table[ports]) {
        return result == 1 && (humans & 3) != 0 && (humans & ~3) == 0 && is_permutation(table);
    }

    // A right move in Controller Select from position pos: the game's step is pos < 2 (left -> middle -> right). In a
    // co-op Season it's pos < 1: from the left to the middle only, so the CPU's side (right) can't be taken.
    inline int32_t right_step(int32_t pos, bool season) { return season ? (pos < 1 ? 1 : 0) : (pos < 2 ? 1 : 0); }
}
