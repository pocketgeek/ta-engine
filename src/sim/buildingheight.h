#pragma once

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <string_view>

namespace ta::sim {

// TotalA.exe 0x47d820(type, footprint-origin cell): the height a building is
// created at. Its creators snap the point first (0x47ddc0: x / z to the
// footprint, y = this << 16; MobileBuild 0x403d2f before 0x485f50, as the
// build cursor 0x4198fe), and 0x485a40 stores that point as the unit's.
//  - Over the yard's cells, those with bit 3 (y O c o f G: land) give lo, the
//    least of their cells' lowest corner (map cell +6), and hi, the greatest
//    of their highest (+5) (0x47d8ce..0x47d8f0). A cell's corners are its own
//    and the next row's and column's heights.
//  - With no such cell (an all-water yard: the shipyards, the floating
//    buildings) the height is the sea less the type's waterline (+0x22c,
//    0x47d92e..0x47d948); else lo, so a building on a slope sits at its
//    lowest corner.
//  - A corner off the map's inner bound (x, z >= 1, x + fx < W, z + fz < H)
//    gives 0 (0x47d961).
// A yard with no map (none in TA's data) counts every cell as land.
inline int retailBuildingHeight(const uint8_t* heights, int width, int height, int sea,
                                std::string_view yardMap, int footX, int footZ, int waterline,
                                int cx, int cz) {
    if (!heights || cx < 1 || cz < 1 || cx + footX >= width || cz + footZ >= height) return 0;
    int lo = 255, hi = 0;
    for (int j = 0; j < footZ; ++j)
        for (int i = 0; i < footX; ++i) {
            if (!yardMap.empty()) {
                const char c = yardMap[size_t(j) * size_t(footX) + size_t(i)];
                if (!(c == 'y' || c == 'O' || c == 'c' || c == 'o' || c == 'f' || c == 'G')) continue;
            }
            for (int dz = 0; dz < 2; ++dz)
                for (int dx = 0; dx < 2; ++dx) {
                    const int h = heights[size_t(cz + j + dz) * size_t(width) + size_t(cx + i + dx)];
                    lo = std::min(lo, h);
                    hi = std::max(hi, h);
                }
        }
    return hi < lo ? int(uint8_t(sea - waterline)) : lo;
}

}  // namespace ta::sim
