/*

MIT License

Copyright (c) 2026 Rix

Permission is hereby granted, free of charge, to any person obtaining a copy
of this software and associated documentation files (the "Software"), to deal
in the Software without restriction, including without limitation the rights
to use, copy, modify, merge, publish, distribute, sublicense, and/or sell
copies of the Software, and to permit persons to whom the Software is
furnished to do so, subject to the following conditions:

The above copyright notice and this permission notice shall be included in all
copies or substantial portions of the Software.

THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR
IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY,
FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE
AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER
LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM,
OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN THE
SOFTWARE.

*/

#pragma once

#include <stdint.h>

// The maze, with no storage of its own. Everything goes through a VRAM
// backend providing:
//   void rect(int x, int y, int w, int h, uint32_t rgb, bool mask);
//   uint16_t read(int x, int y);
// with coordinates relative to the maze area. A pixel with bit 15 set is a
// wall. `rect` with `mask` writes bit 15 as one, without it as zero.
namespace daedalus {

constexpr int GW = 16;
constexpr int GH = 16;
// Cell pitch and wall thickness, in pixels. Walls sit on multiples of P.
constexpr int P = 12;
constexpr int T = 2;
constexpr int MW = GW * P + T;
constexpr int MH = GH * P + T;

// 0xBBGGRR
constexpr uint32_t GLASS = 0xffc860;
constexpr uint32_t BLACK = 0x000000;
constexpr uint32_t EXIT = 0x00ffff;

enum Dir { LEFT = 0, UP = 1, RIGHT = 2, DOWN = 3 };

inline uint32_t xorshift(uint32_t &s) {
    s ^= s << 13;
    s ^= s >> 17;
    s ^= s << 5;
    return s;
}

template <typename VRAM>
class Maze {
  public:
    explicit Maze(VRAM &vram) : m_vram(vram) {}

    // Draws the whole maze for `seed`. The random sequence only depends on
    // the seed, so drawing it again, visible or hidden, gives the same walls.
    void draw(uint32_t seed, bool visible) {
        m_vram.rect(0, 0, MW, MH, BLACK, false);
        m_rng = seed;
        divide(0, 0, GW, GH, visible ? GLASS : BLACK);
        // The outer walls are always visible, as in the remake.
        m_vram.rect(0, 0, MW, T, GLASS, true);
        m_vram.rect(0, GH * P, MW, T, GLASS, true);
        m_vram.rect(0, 0, T, MH, GLASS, true);
        m_vram.rect(GW * P, 0, T, MH, GLASS, true);
        // The ladder.
        m_vram.rect(T, T, P - T, P - T, EXIT, false);
    }

    // vEdge(x, y) is the wall right of cell (x, y), x in [-1, GW - 1].
    // hEdge(x, y) is the wall below cell (x, y), y in [-1, GH - 1].
    bool vEdge(int x, int y) { return isWall((x + 1) * P, y * P + T + (P - T) / 2); }
    bool hEdge(int x, int y) { return isWall(x * P + T + (P - T) / 2, (y + 1) * P); }
    bool canGo(int x, int y, int dir) {
        switch (dir) {
            case LEFT:
                return !vEdge(x - 1, y);
            case UP:
                return !hEdge(x, y - 1);
            case RIGHT:
                return !vEdge(x, y);
            case DOWN:
                return !hEdge(x, y);
        }
        return false;
    }
    // Draws the wall the player bumped into, posts included.
    void reveal(int x, int y, int dir) {
        switch (dir) {
            case LEFT:
                m_vram.rect(x * P, y * P, T, P + T, GLASS, true);
                break;
            case UP:
                m_vram.rect(x * P, y * P, P + T, T, GLASS, true);
                break;
            case RIGHT:
                m_vram.rect((x + 1) * P, y * P, T, P + T, GLASS, true);
                break;
            case DOWN:
                m_vram.rect(x * P, (y + 1) * P, P + T, T, GLASS, true);
                break;
        }
    }

    // FNV-1a over every edge as read back, borders included: right walls
    // row by row, then bottom walls row by row. The host test computes the
    // same value for a seed, so a run on hardware can be checked against it.
    uint32_t edgeHash() {
        uint32_t h = 0x811c9dc5;
        auto mix = [&h](bool b) {
            h ^= b ? 1 : 0;
            h *= 0x01000193;
        };
        for (int y = 0; y < GH; y++)
            for (int x = -1; x < GW; x++) mix(vEdge(x, y));
        for (int y = -1; y < GH; y++)
            for (int x = 0; x < GW; x++) mix(hEdge(x, y));
        return h;
    }

  private:
    bool isWall(int x, int y) { return (m_vram.read(x, y) & 0x8000) != 0; }
    int getRand(int range) { return xorshift(m_rng) % (range + 1); }
    void holeH(int x, int y) { m_vram.rect(x * P + T, (y + 1) * P, P - T, T, BLACK, false); }
    void holeV(int x, int y) { m_vram.rect((x + 1) * P, y * P + T, T, P - T, BLACK, false); }

    // The 2012 remake's algo1, drawing into VRAM instead of setting bits in a
    // grid array: walls below row ysplit - 1 and right of column xsplit - 1,
    // then three holes in three of the four half-walls.
    void divide(int x1, int y1, int x2, int y2, uint32_t wall) {
        int dx = x2 - x1;
        int dy = y2 - y1;
        if ((dx <= 1) || (dy <= 1)) return;

        int xsplit = getRand(dx - 2) + x1 + 1;
        int ysplit = getRand(dy - 2) + y1 + 1;

        m_vram.rect(x1 * P, ysplit * P, (x2 - x1) * P + T, T, wall, true);
        m_vram.rect(xsplit * P, y1 * P, T, (y2 - y1) * P + T, wall, true);

        int nholes = 3;
        int quad = getRand(3);
        int xd1 = xsplit - x1;
        int xd2 = x2 - xsplit;
        int yd1 = ysplit - y1;
        int yd2 = y2 - ysplit;
        if (xd1 == 1) quad = 0;
        if (yd1 == 1) quad = 1;
        if (xd2 == 1) quad = 2;
        if (yd2 == 1) quad = 3;
        for (int i = 0; i < nholes; i++) {
            switch (quad) {
                case 0:
                    holeH(getRand(xd1 - 1) + x1, ysplit - 1);
                    break;
                case 1:
                    holeV(xsplit - 1, getRand(yd1 - 1) + y1);
                    break;
                case 2:
                    holeH(getRand(xd2 - 1) + xsplit, ysplit - 1);
                    break;
                case 3:
                    holeV(xsplit - 1, getRand(yd2 - 1) + ysplit);
                    break;
            }
            quad = (quad + 1) % 4;
        }
        divide(x1, y1, xsplit, ysplit, wall);
        divide(xsplit, y1, x2, ysplit, wall);
        divide(x1, ysplit, xsplit, y2, wall);
        divide(xsplit, ysplit, x2, y2, wall);
    }

    VRAM &m_vram;
    uint32_t m_rng = 0;
};

}  // namespace daedalus
