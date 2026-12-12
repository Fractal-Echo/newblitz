// Unit tests for Co-op Season's rules (src/game/season_coop.h). Run with `make test-coop`.
#include <cstdio>

#include "../src/game/season_coop.h"

using namespace blitz::coop;

static int failures = 0, checks = 0;
#define CHECK(cond)                                                         \
    do {                                                                    \
        checks++;                                                           \
        if (!(cond)) {                                                      \
            fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); \
            failures++;                                                     \
        }                                                                   \
    } while (0)

int main() {
    const int32_t identity[ports] = {0, 1, 2, 3}, swapped[ports] = {2, 1, 0, 3};
    const int32_t dup[ports] = {0, 0, 2, 3}, wild[ports] = {0, 1, 2, 7};
    CHECK(is_permutation(identity) && is_permutation(swapped));
    CHECK(!is_permutation(dup) && !is_permutation(wild));

    // Controller Select's result: go with one or two humans on the left is kept; anything else is one player.
    for (int32_t h = 0; h < 16; h++) {
        bool left = (h & 3) != 0, right = (h & 0xC) != 0;
        CHECK(cs_go(1, h, identity) == (left && !right));
        CHECK(cs_go(1, h, swapped) == (left && !right));
        CHECK(!cs_go(-1, h, identity));  // Back
        CHECK(!cs_go(0, h, identity));
        CHECK(!cs_go(1, h, dup));
    }
    CHECK(cs_go(1, humans_coop, identity) && cs_go(1, humans_solo, identity));
    CHECK(!cs_go(1, 0x13, identity));  // a bit past the four slots

    // Right moves: the game's three positions; in co-op Season nobody gets to the right (2).
    CHECK(right_step(0, false) == 1 && right_step(1, false) == 1 && right_step(2, false) == 0);
    CHECK(right_step(0, true) == 1 && right_step(1, true) == 0 && right_step(2, true) == 0);
    for (int32_t start = 0; start <= 1; start++) {
        int32_t pos = start;
        for (int i = 0; i < 5; i++) pos += right_step(pos, true);  // pushing right over and over
        CHECK(pos == 1);
    }

    // At most two humans, both on the player's (left) side: the bits stay inside slots 0-1.
    CHECK((humans_coop & ~3) == 0 && humans_coop == 3 && humans_solo == 1 && four_players == 1);

    if (failures) {
        fprintf(stderr, "season_coop: %d of %d checks failed\n", failures, checks);
        return 1;
    }
    printf("season_coop: %d checks, all passed\n", checks);
    return 0;
}
