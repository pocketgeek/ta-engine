// Prints src/client/retailwater.h's blue table for a palette.pal, for blue_emu.py.
#include "client/retailwater.h"
#include <cstdio>
int main(int argc, char** argv) {
    uint8_t pal[256][4] = {};
    FILE* f = std::fopen(argv[1], "rb");
    if (!f || std::fread(pal, 1, 1024, f) != 1024) return 1;
    const auto t = ta::water::blueTable(pal);
    for (int i = 0; i < 256; ++i) std::printf(i ? " %d" : "%d", t[size_t(i)]);
    std::printf("\n");
}
