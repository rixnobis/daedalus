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

// Daedalus, after Nicolas 'Pixel' Noble's BASICA game and its 2012 JavaScript
// remake. A maze made of glass, and a lion.
//
// The maze lives only in VRAM. There is no grid in RAM. The generator draws
// the walls straight into an off-screen VRAM area, and every collision test,
// for the player and for the lion, reads a pixel of that area back through
// GP0(C0h). A wall pixel is any pixel with bit 15 (the mask bit) set. Hidden
// walls are 0x8000: black, with the mask bit set, so they display exactly like
// the empty floor around them. Black on black, like COLOR 0 in the original.
// Touching a wall redraws it in colour, still with the mask bit set.

#include <stdint.h>

#include "common/syscalls/syscalls.h"
#include "psyqo/application.hh"
#include "psyqo/font.hh"
#include "psyqo/gpu.hh"
#include "psyqo/hardware/gpu.hh"
#include "psyqo/primitives/control.hh"
#include "psyqo/primitives/misc.hh"
#include "psyqo/primitives/rectangles.hh"
#include "psyqo/primitives/sprites.hh"
#include "psyqo/scene.hh"
#include "psyqo/simplepad.hh"

#include "maze.hh"

namespace {

using daedalus::GH;
using daedalus::GW;
using daedalus::MH;
using daedalus::MW;
using daedalus::P;
using daedalus::T;

// Where the maze lives in VRAM: texture page 8, off the display buffers.
constexpr int16_t MX = 512;
constexpr int16_t MY = 0;
constexpr uint8_t MAZE_PAGE = MX / 64;
// Where the player and lion bitmaps live in VRAM: texture page 12.
constexpr int16_t SX = 768;
constexpr int16_t SY = 0;
constexpr uint8_t SPRITE_PAGE = SX / 64;
constexpr int SPR = 10;
// Where the maze is shown on screen.
constexpr int16_t OX = (320 - MW) / 2;
constexpr int16_t OY = 24;

constexpr psyqo::Color YELLOW = {{.r = 255, .g = 255, .b = 0}};
constexpr psyqo::Color BLUE = {{.r = 96, .g = 200, .b = 255}};
constexpr psyqo::Color TEXT = {{.r = 200, .g = 200, .b = 200}};

// The practice maze: SELECT starts a game from this generator state instead
// of one stirred by the clock, so it is the same maze, the same start and the
// same lion every time, and can be learnt.
constexpr uint32_t PRACTICE_RNG = 0x2029;

class Daedalus final : public psyqo::Application {
    void prepare() override;
    void createScene() override;

  public:
    psyqo::Font<> m_font;
    psyqo::SimplePad m_pad;
};

Daedalus app;

// The maze's VRAM backend, on the real GPU.
struct GpuVRAM {
    // A flat rectangle into the maze area. With `mask` the GPU forces bit 15
    // on every pixel it writes; without it, an untextured primitive writes
    // bit 15 as zero.
    void rect(int x, int y, int w, int h, uint32_t rgb, bool mask) {
        auto &gpu = app.gpu();
        gpu.sendPrimitive(psyqo::Prim::MaskControl(mask ? psyqo::Prim::MaskControl::ForceSet
                                                        : psyqo::Prim::MaskControl::FromSource));
        psyqo::Color c;
        c.packed = rgb;
        psyqo::Prim::Rectangle r(c);
        r.position = {{.x = int16_t(MX + x), .y = int16_t(MY + y)}};
        r.size = {{.w = int16_t(w), .h = int16_t(h)}};
        gpu.sendPrimitive(r);
        gpu.sendPrimitive(psyqo::Prim::MaskControl(psyqo::Prim::MaskControl::FromSource));
    }
    // One VRAM pixel back to the CPU with GP0(C0h): the game's SCREEN().
    uint16_t read(int x, int y) {
        using namespace psyqo::Hardware;
        app.gpu().waitReady();
        GPU::Data = 0xc0000000;
        GPU::Data = uint32_t(MY + y) << 16 | uint32_t(MX + x);
        GPU::Data = 0x00010001;
        while ((GPU::Ctrl & uint32_t(0x08000000)) == 0);
        uint32_t v = GPU::Data;
        return v & 0xffff;
    }
    // Maze writes land outside of the display buffers, and the maze area is
    // later sampled as a texture, so the texture cache has to be flushed.
    void begin() { app.gpu().disableScissor(); }
    void end() {
        app.gpu().sendPrimitive(psyqo::Prim::FlushCache());
        app.gpu().enableScissor();
    }
};

class MazeScene final : public psyqo::Scene {
    void start(StartReason reason) override;
    void frame() override;

    enum State { TITLE, MEMORIZE, PLAY, OVER } m_state = TITLE;

    GpuVRAM m_vram;
    daedalus::Maze<GpuVRAM> m_maze{m_vram};

    void drawMaze(bool visible) {
        m_vram.begin();
        m_maze.draw(m_seed, visible);
        m_vram.end();
    }
    int gameRand(int range) { return daedalus::xorshift(m_gameRng) % (range + 1); }
    void newGame(bool demo, bool practice = false);
    bool evalGame(int dir);
    void gameOver(bool won);
    void demoStep();
    void render();

    uint32_t m_seed = 0;
    uint32_t m_gameRng = 0x2012;
    int m_px = 0, m_py = 0, m_lx = 0, m_ly = 0;
    int m_pending = -1;
    bool m_startPressed = false;
    bool m_selectPressed = false;
    bool m_anyPressed = false;
    bool m_won = false;
    bool m_demo = false;
    uint32_t m_deadline = 0;
    uint32_t m_idleSince = 0;
    // The demo player gropes along the glass with its right hand.
    int m_heading = daedalus::UP;
    int m_try = 0;
    uint32_t m_nextDemoMove = 0;
    unsigned m_moves = 0;
    unsigned m_bumps = 0;
};

MazeScene mazeScene;

// clang-format off
const char *const c_player[SPR] = {
    "..XXXXXX..",
    ".X......X.",
    "X..X..X..X",
    "X........X",
    "X........X",
    "X.X....X.X",
    "X..XXXX..X",
    "X........X",
    ".X......X.",
    "..XXXXXX..",
};
const char *const c_lion[SPR] = {
    "..XXXXXX..",
    ".X......X.",
    "X..XXXX..X",
    "X.X...X..X",
    "X.X...X..X",
    "X.X...X..X",
    "X..XXX.XX.",
    "X.........",
    ".X......X.",
    "..XXXXXX..",
};
// clang-format on

uint16_t s_bitmap[SPR * SPR];

constexpr uint16_t rgb15(unsigned r, unsigned g, unsigned b) { return (r >> 3) | ((g >> 3) << 5) | ((b >> 3) << 10); }

void uploadBitmap(psyqo::GPU &gpu, const char *const *rows, uint16_t colour, int16_t x) {
    for (int y = 0; y < SPR; y++) {
        for (int i = 0; i < SPR; i++) {
            s_bitmap[y * SPR + i] = rows[y][i] == 'X' ? colour : 0;
        }
    }
    gpu.uploadToVRAM(s_bitmap, psyqo::Rect{.a = {.x = x, .y = SY}, .b = {.w = SPR, .h = SPR}});
}

}  // namespace

void Daedalus::prepare() {
    psyqo::GPU::Configuration config;
    config.set(psyqo::GPU::Resolution::W320)
        .set(psyqo::GPU::VideoMode::AUTO)
        .set(psyqo::GPU::ColorMode::C15BITS)
        .set(psyqo::GPU::Interlace::PROGRESSIVE);
    gpu().initialize(config);
}

void Daedalus::createScene() {
    m_font.uploadSystemFont(gpu());
    uploadBitmap(gpu(), c_player, rgb15(255, 255, 255), SX);
    uploadBitmap(gpu(), c_lion, rgb15(255, 140, 0), SX + 16);
    m_pad.initialize();
    pushScene(&mazeScene);
}

void MazeScene::start(StartReason reason) {
    m_idleSince = app.gpu().now();
    app.m_pad.setOnEvent([this](psyqo::SimplePad::Event event) {
        if (event.type != psyqo::SimplePad::Event::ButtonPressed) return;
        if (event.pad != psyqo::SimplePad::Pad1) return;
        m_anyPressed = true;
        switch (event.button) {
            case psyqo::SimplePad::Start:
            case psyqo::SimplePad::Cross:
                m_startPressed = true;
                break;
            case psyqo::SimplePad::Select:
                m_selectPressed = true;
                break;
            case psyqo::SimplePad::Left:
                m_pending = daedalus::LEFT;
                break;
            case psyqo::SimplePad::Up:
                m_pending = daedalus::UP;
                break;
            case psyqo::SimplePad::Right:
                m_pending = daedalus::RIGHT;
                break;
            case psyqo::SimplePad::Down:
                m_pending = daedalus::DOWN;
                break;
            default:
                break;
        }
    });
}

void MazeScene::newGame(bool demo, bool practice) {
    m_demo = demo;
    if (practice) {
        m_gameRng = PRACTICE_RNG;
    } else {
        m_gameRng ^= app.gpu().now() | 1;
    }
    daedalus::xorshift(m_gameRng);
    m_seed = daedalus::xorshift(m_gameRng) | 1;
    drawMaze(true);
    // Everything the game knows about this maze, read back from VRAM.
    ramsyscall_printf("DAEDALUS seed=%08x edges=%08x %s\n", m_seed, m_maze.edgeHash(),
                      demo ? "demo" : practice ? "practice" : "game");
    do {
        m_px = gameRand(GW - 1);
        m_py = gameRand(GH - 1);
    } while ((m_px == 0) && (m_py == 0));
    do {
        m_lx = gameRand(GW - 1);
        m_ly = gameRand(GH - 1);
    } while ((m_lx == m_px) && (m_ly == m_py));
    m_pending = -1;
    m_moves = 0;
    m_bumps = 0;
    m_heading = daedalus::UP;
    m_try = 0;
    m_deadline = app.gpu().now() + 10'000'000;
    m_state = MEMORIZE;
}

void MazeScene::gameOver(bool won) {
    m_won = won;
    m_state = OVER;
    // The hidden maze, read back once more before it gets repainted.
    uint32_t hidden = m_maze.edgeHash();
    drawMaze(true);
    ramsyscall_printf("DAEDALUS %s moves=%u bumps=%u hidden=%08x shown=%08x\n", won ? "escaped" : "eaten", m_moves,
                      m_bumps, hidden, m_maze.edgeHash());
    m_deadline = app.gpu().now() + 5'000'000;
    m_idleSince = app.gpu().now();
}

// The remake's evalGame, with every wall test answered by a VRAM read. A
// bump costs a turn: the lion moves whether the player did or not.
bool MazeScene::evalGame(int dir) {
    bool moved = m_maze.canGo(m_px, m_py, dir);
    m_moves++;
    if (moved) {
        const int dx[4] = {-1, 0, 1, 0};
        const int dy[4] = {0, -1, 0, 1};
        m_px += dx[dir];
        m_py += dy[dir];
    } else {
        m_vram.begin();
        m_maze.reveal(m_px, m_py, dir);
        m_vram.end();
        m_bumps++;
    }

    if ((m_px == 0) && (m_py == 0)) {
        gameOver(true);
        return moved;
    }
    if ((m_lx == m_px) && (m_ly == m_py)) {
        gameOver(false);
        return moved;
    }

    // The lion: one greedy step on each axis, x first, so it moves diagonally
    // when it can and slides along glass it cannot see when it cannot.
    int dx = m_px - m_lx;
    int dy = m_py - m_ly;
    if (dx < 0) {
        if (m_maze.canGo(m_lx, m_ly, daedalus::LEFT)) m_lx--;
    } else if (dx > 0) {
        if (m_maze.canGo(m_lx, m_ly, daedalus::RIGHT)) m_lx++;
    }
    if (dy < 0) {
        if (m_maze.canGo(m_lx, m_ly, daedalus::UP)) m_ly--;
    } else if (dy > 0) {
        if (m_maze.canGo(m_lx, m_ly, daedalus::DOWN)) m_ly++;
    }

    if ((m_lx == m_px) && (m_ly == m_py)) gameOver(false);
    return moved;
}

// The attract mode's player: right hand on the glass. It tries to turn right,
// then straight, then left, then back, and every try that hits glass is a
// bump like any other, revealing the wall and costing a turn.
void MazeScene::demoStep() {
    static constexpr int turns[4] = {1, 0, 3, 2};
    // Directions are numbered LEFT, UP, RIGHT, DOWN: clockwise is +1.
    int dir = (m_heading + turns[m_try]) % 4;
    if (evalGame(dir)) {
        m_heading = dir;
        m_try = 0;
    } else {
        m_try = (m_try + 1) % 4;
    }
}

void MazeScene::render() {
    auto &gpu = app.gpu();
    auto &font = app.m_font;
    gpu.clear();

    if (m_state == TITLE) {
        font.print(gpu, "DAEDALUS", {{.x = 128, .y = 24}}, YELLOW);
        font.print(gpu, "You wake up in a giant room.", {{.x = 16, .y = 64}}, TEXT);
        font.print(gpu, "There is a ladder in one corner,", {{.x = 16, .y = 80}}, TEXT);
        font.print(gpu, "and a very hungry lion. The room", {{.x = 16, .y = 96}}, TEXT);
        font.print(gpu, "is a maze made of glass: you will", {{.x = 16, .y = 112}}, TEXT);
        font.print(gpu, "not see a wall until you touch it.", {{.x = 16, .y = 128}}, TEXT);
        font.print(gpu, "Reach the ladder before he", {{.x = 16, .y = 144}}, TEXT);
        font.print(gpu, "reaches you.", {{.x = 16, .y = 160}}, TEXT);
        font.print(gpu, "Press START", {{.x = 116, .y = 192}}, BLUE);
        font.print(gpu, "SELECT: practice maze", {{.x = 76, .y = 208}}, TEXT);
        return;
    }

    // The maze, straight out of its VRAM area as a 16-bit texture. Floor
    // texels are 0x0000, which the GPU treats as transparent; hidden walls
    // are 0x8000 and draw black.
    psyqo::Prim::TPage page;
    page.attr.setPageX(MAZE_PAGE).setPageY(0).set(psyqo::Prim::TPageAttr::Tex16Bits);
    gpu.sendPrimitive(page);
    psyqo::Prim::Sprite maze;
    maze.position = {{.x = OX, .y = OY}};
    maze.texInfo = {.u = 0, .v = 0};
    maze.size = {{.w = MW, .h = MH}};
    gpu.sendPrimitive(maze);

    page.attr.setPageX(SPRITE_PAGE);
    gpu.sendPrimitive(page);
    psyqo::Prim::Sprite who;
    who.size = {{.w = SPR, .h = SPR}};
    who.position = {{.x = int16_t(OX + m_px * P + T), .y = int16_t(OY + m_py * P + T)}};
    who.texInfo = {.u = 0, .v = 0};
    gpu.sendPrimitive(who);
    who.position = {{.x = int16_t(OX + m_lx * P + T), .y = int16_t(OY + m_ly * P + T)}};
    who.texInfo = {.u = 16, .v = 0};
    gpu.sendPrimitive(who);

    switch (m_state) {
        case MEMORIZE: {
            int32_t left = int32_t(m_deadline - gpu.now());
            int secs = left <= 0 ? 0 : (left + 999'999) / 1'000'000;
            font.printf(gpu, {{.x = 8, .y = 4}}, TEXT, "Memorize the maze: %i", secs);
            break;
        }
        case PLAY:
            font.print(gpu, "Go to the exit! (yellow square)", {{.x = 8, .y = 4}}, TEXT);
            break;
        case OVER:
            font.print(gpu, m_won ? "You escaped!" : "You died...", {{.x = 8, .y = 4}}, m_won ? YELLOW : TEXT);
            if (!m_demo) font.print(gpu, "Press START", {{.x = 8, .y = 222}}, BLUE);
            break;
        default:
            break;
    }
    if (m_demo) font.print(gpu, "DEMO", {{.x = 8, .y = 222}}, BLUE);
    font.printf(gpu, {{.x = 248, .y = 222}}, TEXT, "%08x", m_seed);
}

void MazeScene::frame() {
    auto &gpu = app.gpu();
    uint32_t now = gpu.now();
    bool start = m_startPressed;
    bool select = m_selectPressed;
    bool any = m_anyPressed;
    m_startPressed = false;
    m_selectPressed = false;
    m_anyPressed = false;
    if (any) m_idleSince = now;

    // Any button during the attract mode goes back to the title.
    if (m_demo && any) {
        m_demo = false;
        m_state = TITLE;
        m_pending = -1;
        render();
        return;
    }

    switch (m_state) {
        case TITLE:
            m_pending = -1;
            if (start) {
                newGame(false);
            } else if (select) {
                newGame(false, true);
            } else if (now - m_idleSince >= 8'000'000) {
                newGame(true);
            }
            break;
        case OVER:
            m_pending = -1;
            if (m_demo) {
                if (int32_t(m_deadline - now) <= 0) {
                    m_demo = false;
                    m_state = TITLE;
                    m_idleSince = now;
                }
            } else if (start) {
                newGame(false);
            } else if (select) {
                newGame(false, true);
            } else if (now - m_idleSince >= 30'000'000) {
                m_state = TITLE;
                m_idleSince = now;
            }
            break;
        case MEMORIZE:
            m_pending = -1;
            if (int32_t(m_deadline - now) <= 0) {
                drawMaze(false);
                m_state = PLAY;
                m_nextDemoMove = now;
            }
            break;
        case PLAY:
            if (m_demo) {
                if (int32_t(m_nextDemoMove - now) <= 0) {
                    m_nextDemoMove = now + 150'000;
                    demoStep();
                }
            } else if (m_pending >= 0) {
                int dir = m_pending;
                m_pending = -1;
                evalGame(dir);
            }
            break;
    }
    render();
}

int main() { return app.run(); }
