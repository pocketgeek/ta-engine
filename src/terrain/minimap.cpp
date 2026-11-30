#include "terrain/minimap.h"
#include "hpi/hpi.h"

#include <algorithm>
#include <array>
#include <stdexcept>
#include <vector>

namespace ta::terrain {

ta::gaf::Palette loadGamePalette(const ta::hpi::Vfs& vfs) {
    try { return ta::gaf::Palette::fromBytes(vfs.read("palettes/palette.pal"), "palette.pal"); }
    catch (const std::exception&) {}
    // No palette: a grayscale ramp still yields a usable index map.
    ta::gaf::Palette pal{};
    for (int i = 0; i < 256; ++i) {
        pal.rgba[i][0] = pal.rgba[i][1] = pal.rgba[i][2] = uint8_t(i);
        pal.rgba[i][3] = 255;
    }
    return pal;
}

namespace {

uint8_t nearestIndex(const ta::gaf::Palette& pal, int r, int g, int b) {
    int best = 0, bestD = 1 << 30;
    for (int i = 0; i < 256; ++i) {
        int dr = r - pal.rgba[i][0], dg = g - pal.rgba[i][1], db = b - pal.rgba[i][2];
        int d = dr * dr + dg * dg + db * db;
        if (d < bestD) { bestD = d; best = i; }
    }
    return uint8_t(best);
}

// Resample the block-colour grid to (tw x th) and index against the palette.
std::vector<uint8_t> indexedMinimap(const std::vector<uint8_t>& grid, int gw, int gh,
                                    int tw, int th, const ta::gaf::Palette& pal) {
    std::vector<uint8_t> out(size_t(tw) * th, 0);
    for (int y = 0; y < th; ++y)
        for (int x = 0; x < tw; ++x) {
            int sx = gw > 0 ? std::min(gw - 1, x * gw / tw) : 0;
            int sy = gh > 0 ? std::min(gh - 1, y * gh / th) : 0;
            const uint8_t* c = &grid[(size_t(sy) * gw + sx) * 3];
            out[size_t(y) * tw + x] = nearestIndex(pal, c[0], c[1], c[2]);
        }
    return out;
}

// The map's own 8-bit tiles: each block's colour is its tile's mean through
// the game palette (blocksX x blocksY RGB).
std::vector<uint8_t> taBlockGrid(const ta::tnt::Map& map, const ta::gaf::Palette& pal) {
    std::vector<std::array<uint8_t,3>> mean(size_t(map.tileCount));
    for (size_t t = 0; t < mean.size(); ++t) {
        uint32_t r = 0, g = 0, b = 0;
        for (size_t i = 0; i < 1024; ++i) {
            const uint8_t* c = pal.rgba[map.tileGfx[t * 1024 + i]];
            r += c[0]; g += c[1]; b += c[2];
        }
        mean[t] = {uint8_t(r / 1024), uint8_t(g / 1024), uint8_t(b / 1024)};
    }
    std::vector<uint8_t> grid(size_t(map.blocksX) * map.blocksY * 3, 0);
    for (size_t i = 0; i < size_t(map.blocksX) * map.blocksY && i < map.tileIndex.size(); ++i) {
        const uint16_t t = map.tileIndex[i];
        if (t < mean.size()) std::copy(mean[t].begin(), mean[t].end(), grid.begin() + std::ptrdiff_t(i * 3));
    }
    return grid;
}

bool hasOwnTiles(const ta::tnt::Map& map) {
    return map.tileCount > 0 && map.tileGfx.size() >= size_t(map.tileCount) * 1024;
}

// The kTaMinimap-square indexed picture of a block-colour grid.
std::vector<uint8_t> taMinimap(const std::vector<uint8_t>& grid, int blocksX, int blocksY, const ta::gaf::Palette& pal) {
    const auto fit = taMinimapFit(blocksX, blocksY);
    const auto fitted = indexedMinimap(grid, blocksX, blocksY, fit.width, fit.height, pal);
    std::vector<uint8_t> out(size_t(kTaMinimap) * kTaMinimap, 0);
    for (int y = 0; y < fit.height; ++y)
        std::copy_n(fitted.begin() + std::ptrdiff_t(y) * fit.width, fit.width, out.begin() + std::ptrdiff_t(y) * kTaMinimap);
    return out;
}

} // namespace

MinimapFit taMinimapFit(int blocksX, int blocksY) {
    const int longSide = std::max({1, blocksX, blocksY});
    return {std::max(1, blocksX * kTaMinimap / longSide), std::max(1, blocksY * kTaMinimap / longSide)};
}

MinimapFit minimapContent(const ta::tnt::Map& map) {
    if (map.tileCount > 0 && map.minimapW == kTaMinimap && map.minimapH == kTaMinimap)
        return taMinimapFit(map.blocksX, map.blocksY);
    return {map.minimapW, map.minimapH};
}

MinimapPreview minimapPreview(const ta::tnt::Map& map,const ta::gaf::Palette& palette,
                              std::shared_ptr<const std::atomic_bool> stop) {
    MinimapPreview result;
    if(map.blocksX<=0 || map.blocksY<=0 || !hasOwnTiles(map))return result;
    // The 252x252 picture generateMinimap saves.
    const auto grid=taBlockGrid(map,palette);
    if(stop && stop->load(std::memory_order_relaxed))return result;
    const auto indexed=taMinimap(grid,map.blocksX,map.blocksY,palette);
    const auto fit=taMinimapFit(map.blocksX,map.blocksY);
    result.contentW=fit.width;result.contentH=fit.height;
    if(stop && stop->load(std::memory_order_relaxed))return result;
    result.rgba.resize(indexed.size()*4);
    for(size_t i=0;i<indexed.size();++i)std::copy(palette.rgba[indexed[i]],palette.rgba[indexed[i]]+4,result.rgba.begin()+i*4);
    return result;
}

void generateMinimap(ta::tnt::Map& map, const ta::gaf::Palette& pal,
                     std::shared_ptr<const std::atomic_bool> stop) {
    if (map.blocksX <= 0 || map.blocksY <= 0 || !hasOwnTiles(map)) return;
    // One 252x252 picture (TNT 0x2000 has a single minimap).
    const auto grid = taBlockGrid(map, pal);
    if(stop && stop->load())throw std::runtime_error("Save cancelled");
    map.minimapW = kTaMinimap; map.minimapH = kTaMinimap;
    map.minimap = taMinimap(grid, map.blocksX, map.blocksY, pal);
}

} // namespace ta::terrain
