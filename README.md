# Daedalus

A PlayStation port of Nicolas 'Pixel' Noble's Daedalus: you and a hungry lion in a maze made of glass. You can't see a wall until you touch it. Reach the ladder (yellow square) before the lion reaches you.

The original was a BASICA game that kept the maze in text VRAM, hidden black on black, and found the walls by reading the screen back with `SCREEN()`. His 2012 JavaScript remake is at https://static.grumpycoder.net/pixel/Daedalus/ and this port follows its rules: recursive division with three holes per split, a 10 second look at the maze, one step per press, a bump reveals the wall and still costs a turn, and the lion takes one greedy step per axis, so it cuts corners diagonally and slides along glass it cannot see.

Here too the maze only exists in VRAM. The generator draws it into an off-screen area, and both the player and the lion test walls by reading single pixels back with GP0(C0h). A wall is any pixel with the mask bit set: hidden walls are 0x8000, black like the floor. Each frame shows that area as a 16-bit texture, so there is no grid in RAM at all.

D-pad moves, START begins a game. Left alone on the title screen it plays a demo with a right-hand-on-the-glass player. Each maze prints `DAEDALUS seed=... edges=...` to the TTY; `test/maze-test.cpp` builds on the host with `g++ -std=c++20 -I. test/maze-test.cpp -o maze-test`, checks the maze against the remake's grid version over 20000 seeds, and `maze-test <seed>` prints the edge hash a run should report.

Build with `make` after `git submodule update --init --recursive`; it needs a mipsel-none-elf toolchain, see [nugget](https://github.com/pcsx-redux/nugget).

clangd works without setting anything up: `compile_flags.txt` and `.clangd` have the flags. It needs the submodules,
`mipsel-none-elf-g++` on `PATH` (a link to `mipsel-linux-gnu-g++` with that name will do),
and an editor that passes `--query-driver=**/mipsel-*-g*` to clangd, as `.vscode/` does.
