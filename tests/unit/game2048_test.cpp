// The rules of the example game sdk/examples/2048, which the game compiles to
// WebAssembly: moves, merges, the score, new tiles and the end of a game.
#include "../../sdk/examples/2048/game.h"

#include <cstring>

#include "test.h"

namespace {

g_board board(std::initializer_list<int> cells, unsigned score = 0) {
    g_board b{};
    int i = 0;
    for (int c : cells) b.cell[i++] = static_cast<unsigned char>(c);
    b.score = score;
    return b;
}

int can_move(std::initializer_list<int> cells) {
    g_board b = board(cells);
    return g_can_move(&b);
}

bool same(const g_board& a, const g_board& b) {
    return std::memcmp(a.cell, b.cell, G_CELLS) == 0 && a.score == b.score;
}

}  // namespace

// Exponents: 1 is a 2, 2 a 4. Each pair merges once, the one nearest the edge first.
TEST(game2048_merges_each_pair_once_nearest_the_edge_first) {
    g_board b = board({1, 1, 1, 0,  1, 1, 1, 1,  2, 1, 1, 0,  0, 0, 0, 0});
    g_move m{};
    CHECK_EQ(g_move_board(&b, G_LEFT, &m), 1);
    // 2 2 2 . is 4 2; 2 2 2 2 is 4 4, not 8; 4 2 2 is 4 4, not 8.
    CHECK(same(b, board({2, 1, 0, 0,  2, 2, 0, 0,  2, 2, 0, 0,  0, 0, 0, 0}, 4 + 8 + 4)));
    CHECK_EQ(m.gained, 16u);
    CHECK_EQ(m.merged, (1u << 0) | (1u << 4) | (1u << 5) | (1u << 9));
}

TEST(game2048_moves_toward_each_side) {
    g_board start = board({1, 0, 0, 1,  0, 0, 0, 0,  0, 0, 0, 0,  2, 0, 0, 0});
    g_board b = start;
    CHECK_EQ(g_move_board(&b, G_RIGHT, nullptr), 1);
    CHECK(same(b, board({0, 0, 0, 2,  0, 0, 0, 0,  0, 0, 0, 0,  0, 0, 0, 2}, 4)));
    b = start;
    CHECK_EQ(g_move_board(&b, G_DOWN, nullptr), 1);
    CHECK(same(b, board({0, 0, 0, 0,  0, 0, 0, 0,  1, 0, 0, 0,  2, 0, 0, 1})));
    b = start;
    CHECK_EQ(g_move_board(&b, G_UP, nullptr), 1);
    CHECK(same(b, board({1, 0, 0, 1,  2, 0, 0, 0,  0, 0, 0, 0,  0, 0, 0, 0})));
}

// What the game animates: every tile's way, the two of a merge to one cell.
TEST(game2048_slides_name_every_tile) {
    g_board b = board({0, 1, 0, 1,  3, 0, 0, 0,  0, 0, 0, 0,  0, 0, 0, 0});
    g_move m{};
    CHECK_EQ(g_move_board(&b, G_LEFT, &m), 1);
    CHECK_EQ(m.slides, 3);
    CHECK_EQ(m.slide[0].from, 1);
    CHECK_EQ(m.slide[0].to, 0);
    CHECK_EQ(m.slide[1].from, 3);
    CHECK_EQ(m.slide[1].to, 0);
    CHECK_EQ(m.slide[1].exp, 1);
    // A tile that stays is named too, from its cell to itself.
    CHECK_EQ(m.slide[2].from, 4);
    CHECK_EQ(m.slide[2].to, 4);
}

// A move that changes nothing is no move: the board and score stay, and no tile comes.
TEST(game2048_a_move_that_changes_nothing_does_not_count) {
    g_board start = board({1, 2, 0, 0,  3, 0, 0, 0,  0, 0, 0, 0,  0, 0, 0, 0}, 12);
    g_board b = start;
    CHECK_EQ(g_move_board(&b, G_LEFT, nullptr), 0);
    CHECK_EQ(g_move_board(&b, G_UP, nullptr), 0);
    CHECK(same(b, start));
}

TEST(game2048_spawns_in_an_empty_cell) {
    g_board b = board({1, 1, 1, 1,  1, 1, 1, 1,  1, 1, 1, 1,  1, 1, 0, 1});
    // Whatever the random bits, the one empty cell.
    CHECK_EQ(g_spawn(&b, 0xffffffffu), 14);
    CHECK_EQ(g_spawn(&b, 0), -1);
    // A 4 for the top tenth of the low byte, else a 2.
    g_board e{};
    g_spawn(&e, 0x00000000u);
    g_spawn(&e, 0x000001ffu);
    int twos = 0, fours = 0;
    for (int i = 0; i < G_CELLS; ++i) twos += e.cell[i] == 1, fours += e.cell[i] == 2;
    CHECK_EQ(twos, 1);
    CHECK_EQ(fours, 1);
}

TEST(game2048_can_move_while_a_cell_is_empty_or_two_neighbours_match) {
    CHECK_EQ(can_move({1, 2, 1, 2,  2, 1, 2, 1,  1, 2, 1, 2,  2, 1, 2, 1}), 0);
    CHECK_EQ(can_move({1, 2, 1, 2,  2, 1, 2, 1,  1, 2, 1, 2,  2, 1, 2, 0}), 1);
    // Side by side, and one above the other.
    CHECK_EQ(can_move({1, 2, 1, 2,  2, 1, 2, 1,  1, 2, 1, 2,  2, 1, 1, 3}), 1);
    CHECK_EQ(can_move({1, 2, 1, 2,  2, 1, 2, 1,  1, 2, 1, 3,  2, 1, 2, 3}), 1);
    // The last of a row and the first of the next are not neighbours.
    CHECK_EQ(can_move({1, 2, 1, 2,  2, 1, 2, 1,  1, 2, 1, 2,  2, 1, 2, 3}), 0);
}

TEST(game2048_new_game_has_two_tiles_and_no_score) {
    g_board b = board({5, 5, 5, 5}, 99);
    g_new(&b, 0x1234u, 0xabcdu);
    int tiles = 0;
    for (int i = 0; i < G_CELLS; ++i) tiles += b.cell[i] != 0;
    CHECK_EQ(tiles, 2);
    CHECK_EQ(b.score, 0u);
}
