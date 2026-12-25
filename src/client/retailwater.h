#pragma once

// How TA draws the part of a unit under the sea, TotalA.exe 0x459200.
//
// Only a unit drawn through a height-buffered object bitmap is cut: a ZBuffer=1
// type (+0x114 bit 0) or one under construction (0x4586d6..0x458719; every sub
// and amphibian in the game carries ZBuffer=1). Each pixel's height byte is the
// model-up y >> 16 plus 50, or 125 for a digger (client/nanoframe.h). After the
// model is drawn, with depth = sea level - the unit's whole-pixel height
// (0x4596eb..0x459701), if depth > 0 every pixel whose byte is at or below
// (depth + bias) & 0xff -- the pixels at or under the sea surface -- is
//   - recoloured through the BLUE TABLE (0x4b96e0) when the unit is the local
//     player's (unit+0xff == G+0x2a43) or a sonar contact of it (+0x110 bit 9),
//   - else made transparent (0x4ba1b0): only the part above the sea shows.
// (0x459724..0x459750.) A digger then loses every pixel at or below 125, its
// part under its own base, whatever the sea (0x459755..0x459771).
//
// The BLUE TABLE (0x4ba700, filled by 0x4baf30): for each palette entry the
// nearest entry to (r>>1, g>>1, (b>>1)+50) (0x4baf72..0x4bafca), by the
// palette search below.

#include <array>
#include <cstddef>
#include <cstdint>
#include <utility>

namespace ta::water {

constexpr int kHeightBias = 50, kDiggerHeightBias = 125;   // 0x459a3c / 0x459a39

// The cut level for a unit at whole-pixel height `height` under sea level `sea`
// (the u8 at G+0x1427f), or -1 when the unit is not under the sea.
inline int cutLevel(int sea, int height, bool digger) {
    const int depth = sea - height;
    if (depth <= 0) return -1;
    return (depth + (digger ? kDiggerHeightBias : kHeightBias)) & 0xff;
}

// The colour the blue table maps an entry to, before the palette search.
inline std::array<uint8_t, 3> blueTarget(uint8_t r, uint8_t g, uint8_t b) {
    return {uint8_t(r >> 1), uint8_t(g >> 1), uint8_t((b >> 1) + 50)};
}

// TA's nearest-palette search. 0x4ba920 sorts the entries by r+g+b (an exchange
// sort, swapping on a strictly greater sum); 0x4ba9d0 then scans in that order,
// skipping a sum under the target's - 40 and stopping at one over its + 40, and
// keeps the first least squared distance. With no candidate it answers the
// entry at the position the scan stopped (as a byte: 256 is 0).
class PaletteSearch {
public:
    explicit PaletteSearch(const uint8_t (*palette)[4]) : pal_(palette) {
        for (int i = 0; i < 256; ++i) {
            sums_[std::size_t(i)] = int(palette[i][0]) + palette[i][1] + palette[i][2];
            order_[std::size_t(i)] = uint8_t(i);
        }
        for (int i = 0; i < 256; ++i)
            for (int j = i + 1; j < 256; ++j)
                if (sums_[std::size_t(i)] > sums_[std::size_t(j)]) {
                    std::swap(sums_[std::size_t(i)], sums_[std::size_t(j)]);
                    std::swap(order_[std::size_t(i)], order_[std::size_t(j)]);
                }
    }
    uint8_t nearest(uint8_t r, uint8_t g, uint8_t b) const {
        const int sum = int(r) + g + b;
        int best = 1000000000, at = 0;
        bool found = false;
        int pos = 0;
        for (; pos < 256; ++pos) {
            const int s = sums_[std::size_t(pos)];
            if (s < sum - 40) continue;
            if (s > sum + 40) break;
            const uint8_t* e = pal_[order_[std::size_t(pos)]];
            const int dr = int(e[0]) - r, dg = int(e[1]) - g, db = int(e[2]) - b;
            const int d = dr * dr + dg * dg + db * db;
            if (d < best) { best = d; at = pos; found = true; }
        }
        if (!found) at = pos;
        return order_[std::size_t(at & 0xff)];
    }

private:
    const uint8_t (*pal_)[4];
    std::array<int, 256> sums_{};
    std::array<uint8_t, 256> order_{};
};

// The 256-entry blue table for `palette` (RGBx rows).
inline std::array<uint8_t, 256> blueTable(const uint8_t (*palette)[4]) {
    const PaletteSearch search(palette);
    std::array<uint8_t, 256> table{};
    for (int i = 0; i < 256; ++i) {
        const auto t = blueTarget(palette[i][0], palette[i][1], palette[i][2]);
        table[std::size_t(i)] = search.nearest(t[0], t[1], t[2]);
    }
    return table;
}

}  // namespace ta::water
