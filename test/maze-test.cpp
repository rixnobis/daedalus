// Host-side check of maze.hh against a straight port of the 2012 remake's
// grid-array algo1, using an array that behaves like the GPU's mask bit.
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <vector>

#include "../maze.hh"

using namespace daedalus;

struct ArrayVRAM {
    uint16_t px[MH][MW];
    void rect(int x, int y, int w, int h, uint32_t rgb, bool mask) {
        uint16_t c = ((rgb & 0xff) >> 3) | (((rgb >> 8) & 0xff) >> 3) << 5 | (((rgb >> 16) & 0xff) >> 3) << 10;
        if (mask) c |= 0x8000;
        for (int j = y; j < y + h; j++)
            for (int i = x; i < x + w; i++) {
                if (i < 0 || j < 0 || i >= MW || j >= MH) {
                    printf("rect out of maze area: %i,%i\n", i, j);
                    exit(1);
                }
                px[j][i] = c;
            }
    }
    uint16_t read(int x, int y) {
        if (x < 0 || y < 0 || x >= MW || y >= MH) {
            printf("read out of maze area: %i,%i\n", x, y);
            exit(1);
        }
        return px[y][x];
    }
};

// The remake's algo1 verbatim, on a grid array, same RNG.
static uint32_t refRng;
static int getRand(int range) { return xorshift(refRng) % (range + 1); }
static void algo1(int x1, int y1, int x2, int y2, int a[GW][GH]) {
    int dx = x2 - x1, dy = y2 - y1, x, y, i;
    if ((dx <= 1) || (dy <= 1)) return;
    int xsplit = getRand(dx - 2) + x1 + 1;
    int ysplit = getRand(dy - 2) + y1 + 1;
    for (x = x1; x < x2; x++) a[x][ysplit - 1] |= 2;
    for (y = y1; y < y2; y++) a[xsplit - 1][y] |= 1;
    int nholes = 3, quad = getRand(3);
    int xd1 = xsplit - x1, xd2 = x2 - xsplit, yd1 = ysplit - y1, yd2 = y2 - ysplit;
    if (xd1 == 1) quad = 0;
    if (yd1 == 1) quad = 1;
    if (xd2 == 1) quad = 2;
    if (yd2 == 1) quad = 3;
    for (i = 0; i < nholes; i++) {
        int t = 0;
        switch (quad) {
            case 0: x = getRand(xd1 - 1) + x1; y = ysplit - 1; t = 2; break;
            case 1: x = xsplit - 1; y = getRand(yd1 - 1) + y1; t = 1; break;
            case 2: x = getRand(xd2 - 1) + xsplit; y = ysplit - 1; t = 2; break;
            case 3: x = xsplit - 1; y = getRand(yd2 - 1) + ysplit; t = 1; break;
        }
        a[x][y] &= ~t;
        quad = (quad + 1) % 4;
    }
    algo1(x1, y1, xsplit, ysplit, a);
    algo1(xsplit, y1, x2, ysplit, a);
    algo1(x1, ysplit, xsplit, y2, a);
    algo1(xsplit, ysplit, x2, y2, a);
}

int main(int argc, char **argv) {
    static ArrayVRAM v, h;
    Maze<ArrayVRAM> mv(v), mh(h);
    // maze-test <seed>: the edge hash a run should print for that seed.
    if (argc > 1) {
        uint32_t seed = strtoul(argv[1], nullptr, 16);
        mv.draw(seed, true);
        mh.draw(seed, false);
        printf("seed=%08x edges=%08x hidden=%08x\n", seed, mv.edgeHash(), mh.edgeHash());
        return 0;
    }
    int fails = 0, seeds = 0, walls = 0, holesChecked = 0;
    uint32_t s = 0x2012;
    for (int n = 0; n < 20000; n++) {
        uint32_t seed = xorshift(s) | 1;
        seeds++;
        mv.draw(seed, true);
        mh.draw(seed, false);
        int a[GW][GH];
        memset(a, 0, sizeof(a));
        for (int x = 0; x < GW; x++) a[x][GH - 1] = 2;
        for (int y = 0; y < GH; y++) a[GW - 1][y] |= 1;
        refRng = seed;
        algo1(0, 0, GW, GH, a);
        // Every edge, borders included, must agree with the grid.
        for (int y = 0; y < GH; y++)
            for (int x = -1; x < GW; x++) {
                bool want = x < 0 ? true : (a[x][y] & 1);
                if (mv.vEdge(x, y) != want || mh.vEdge(x, y) != want) fails++;
                walls += want;
            }
        for (int y = -1; y < GH; y++)
            for (int x = 0; x < GW; x++) {
                bool want = y < 0 ? true : (a[x][y] & 2);
                if (mv.hEdge(x, y) != want || mh.hEdge(x, y) != want) fails++;
                holesChecked += !want;
            }
        // Hidden maze: same mask bits as the visible one, and nothing
        // visible inside except the ladder.
        for (int y = T; y < MH - T; y++)
            for (int x = T; x < MW - T; x++) {
                if ((v.px[y][x] & 0x8000) != (h.px[y][x] & 0x8000)) fails++;
                bool ladder = x < P && y < P;
                if (!ladder && (h.px[y][x] & 0x7fff)) fails++;
            }
        // Every cell reachable from the ladder.
        bool seen[GW][GH] = {};
        std::vector<int> q{0};
        seen[0][0] = true;
        int count = 0;
        while (!q.empty()) {
            int c = q.back();
            q.pop_back();
            count++;
            int x = c % GW, y = c / GW;
            const int ddx[4] = {-1, 0, 1, 0}, ddy[4] = {0, -1, 0, 1};
            for (int d = 0; d < 4; d++) {
                if (!mh.canGo(x, y, d)) continue;
                int nx = x + ddx[d], ny = y + ddy[d];
                if (nx < 0 || ny < 0 || nx >= GW || ny >= GH) { fails++; continue; }
                if (!seen[nx][ny]) { seen[nx][ny] = true; q.push_back(ny * GW + nx); }
            }
        }
        if (count != GW * GH) fails++;
        // Revealing a wall changes its colour and nothing that is probed.
        for (int y = 0; y < GH; y++)
            for (int x = 0; x < GW; x++)
                for (int d = 0; d < 4; d++)
                    if (!mh.canGo(x, y, d)) {
                        mh.reveal(x, y, d);
                        if (mh.canGo(x, y, d)) fails++;
                    }
        for (int y = 0; y < GH; y++)
            for (int x = -1; x < GW; x++)
                if (mh.vEdge(x, y) != mv.vEdge(x, y)) fails++;
        for (int y = -1; y < GH; y++)
            for (int x = 0; x < GW; x++)
                if (mh.hEdge(x, y) != mv.hEdge(x, y)) fails++;
    }
    printf("seeds=%i walls=%i open-h-edges=%i fails=%i\n", seeds, walls, holesChecked, fails);
    printf(fails ? "FAIL\n" : "PASS\n");
    return fails ? 1 : 0;
}
