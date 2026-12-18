// The hit test of the example game sdk/examples/dodge, which the game compiles
// to WebAssembly: a block hits the ship only over its drawn pixels.
#include "../../sdk/examples/dodge/ship.h"

#include "test.h"

// Rows are from the ship's top; columns from its left. The ship's outline:
// row 0 is drawn at columns 11-12 only, rows 13-15 at column 0, and row 15
// leaves columns 4-19 empty. Blocks here are 12 rows tall, as the game's.
TEST(dodge_hits_only_drawn_pixels) {
    // A block resting across the box's top-left corner, off the tip: no hit.
    CHECK_EQ(ship_hit(-10, 20, 12, -11, -11), 0);
    // Over the tip.
    CHECK_EQ(ship_hit(11, 1, 12, -11, -11), 1);
    // Beside the ship: no hit, whatever the rows.
    CHECK_EQ(ship_hit(-16, 16, 12, -12, 8), 0);
    CHECK_EQ(ship_hit(SHIP_W, 16, 12, -12, 8), 0);
    // The left wingtip's one column: rows 0-12 empty, rows 13-15 drawn.
    CHECK_EQ(ship_hit(-15, 16, 12, 1, 1), 0);
    CHECK_EQ(ship_hit(-15, 16, 12, 2, 2), 1);
    // Between the tails at the bottom row.
    CHECK_EQ(ship_hit(4, 16, 12, 15, 15), 0);
    CHECK_EQ(ship_hit(4, 16, 12, 14, 14), 1);
}

// A block falls up to 18 px a frame: its bottom edge sweeps the rows between.
TEST(dodge_hits_along_the_fall_of_the_bottom_edge) {
    // From above the wingtip's rows to below them: rows 1 to 18 tested.
    CHECK_EQ(ship_hit(-15, 16, 12, -11, 7), 1);
    // A fall that starts below the ship is no hit.
    CHECK_EQ(ship_hit(-15, 16, 12, 16, 30), 0);
}

// The rows a block's top left behind in a frame are not tested: the ship
// may have moved under them after the block went by.
TEST(dodge_trail_above_the_block_is_no_hit) {
    // Top from row 10 to 18: the block covered rows 10-21 and now 18-29, below
    // the ship, which then moved under its columns (the tail at row 14).
    CHECK_EQ(ship_hit(4, 16, 12, 10, 18), 0);
    // Falling less than its height, the block's new body is tested whole:
    // columns 6-7 are empty in the rows its bottom edge swept (14-15).
    CHECK_EQ(ship_hit(6, 2, 12, 2, 4), 1);
}
