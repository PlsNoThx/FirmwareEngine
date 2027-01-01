/* cc -g -fsanitize=address,undefined -Icomponents/app_tumble test/test_tumble.c -o /tmp/tt && /tmp/tt */
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include "tumble.h"

int main(void)
{
    tumble_t g;
    /* a full row clears and the rows above move down */
    tumble_start(&g, 1);
    for (int x = 2; x < TUMBLE_W; x++) g.well[TUMBLE_H - 1][x] = 1;
    g.well[TUMBLE_H - 2][7] = 2;
    g.kind = 0; g.n = 2; g.at[0] = (tumble_pt_t){0, 0}; g.at[1] = (tumble_pt_t){1, 0}; g.x = 0; g.y = 0;
    tumble_drop(&g);
    assert(g.rows == 1 && g.well[TUMBLE_H - 1][7] == 2 && !g.well[TUMBLE_H - 1][0]);

    /* random play never leaves the well and always ends */
    for (int seed = 0; seed < 5000; seed++) {
        srand(seed);
        tumble_start(&g, seed);
        int moves = 0;
        while (!g.over && moves++ < 20000) {
            switch (rand() % 5) {
            case 0: tumble_move(&g, -1); break;
            case 1: tumble_move(&g, 1); break;
            case 2: tumble_turn(&g, rand() % 2 ? 1 : -1); break;
            case 3: tumble_drop(&g); break;
            default: tumble_step(&g);
            }
            if (!g.over) assert(tumble_fits(&g, g.at, g.x, g.y));
        }
        assert(g.over);
    }
    puts("tumble: ok");
    return 0;
}
