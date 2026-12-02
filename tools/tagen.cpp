// tagen <install-dir> <world 0-14> <out.png|-> [seed] [cells] [key=value ...]
// tagen <install-dir> --id <map id> [out.png]
//
// Build a TA random map (tnt/mapgen_ta.cpp); render it through the terrain compositor
// when an output file is named ("-" for none); print the map id the game accepts as a
// map name, the map's hash (as mapgen_test folds it) and what the recipe's sliders
// change: the sea (its share, how much of the map edge it holds, the separate land
// masses), the relief and the features by name.
// key=value sets a recipe field: players, w, h (cells), hills, water, shoreline, islands,
// metal, trees, rocks, ver (the recipe version: 14, or 13, 12, 11 or 10 for the map an older build made).
#include "hpi/hpi.h"
#include "terrain/terrain.h"
#include "tnt/mapgen.h"
#include "util/png.h"

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <map>
#include <string>
#include <vector>

namespace {
uint64_t hash(const ta::mapgen::Result& r) {
    uint64_t h = 1469598103934665603ULL;
    const auto mix = [&](uint64_t n) { for (int i = 0; i < 8; ++i) { h ^= (n >> (i * 8)) & 255; h *= 1099511628211ULL; } };
    const auto& m = r.map;
    mix(uint64_t(m.width)); mix(uint64_t(m.height)); mix(uint64_t(m.seaLevel));
    for (auto n : m.heights) mix(n);
    for (auto n : m.features) mix(n);
    for (auto n : m.tileIndex) mix(n);
    for (auto n : m.tileGfx) mix(n);
    for (const auto& s : m.featureNames) { for (unsigned char c : s) mix(c); mix(0); }
    for (auto [x, z] : r.starts) { mix(uint64_t(x)); mix(uint64_t(z)); }
    return h;
}

bool setField(ta::mapgen::Params& p, const std::string& key, long value) {
    if (key == "players") p.players = uint8_t(value);
    else if (key == "w") p.widthCells = uint16_t(value);
    else if (key == "h") p.heightCells = uint16_t(value);
    else if (key == "hills") p.reliefDensity = uint8_t(value);
    else if (key == "water") p.waterDensity = uint8_t(value);
    else if (key == "metal") p.metalDensity = uint8_t(value);
    else if (key == "shoreline") p.shoreline = uint8_t(value);
    else if (key == "islands") p.islands = uint8_t(value);
    else if (key == "ver") p.formatVer = uint16_t(value);
    else if (key == "trees") p.treeDensity = uint8_t(value);
    else if (key == "rocks") p.rockDensity = uint8_t(value);
    else return false;
    return true;
}

void stats(const ta::mapgen::Result& r) {
    const auto& m = r.map;
    const int w = m.width, h = m.height;
    const size_t cells = size_t(w) * size_t(h);
    const auto sea = [&](int x, int z) { return m.seaLevel > 0 && m.heights[size_t(z) * w + x] <= m.seaLevel; };
    // The sea: its share of the map and of the map's edge cells.
    size_t seaCells = 0, edgeCells = 0, edgeSea = 0;
    for (int z = 0; z < h; ++z)
        for (int x = 0; x < w; ++x) {
            const bool edge = x == 0 || z == 0 || x == w - 1 || z == h - 1;
            const bool s = sea(x, z);
            seaCells += s; edgeCells += edge; edgeSea += edge && s;
        }
    // The land masses: 4-connected cells above the sea.
    std::vector<int> mass(cells, -1);
    std::vector<size_t> sizes;
    std::vector<int> stack;
    for (int z = 0; z < h; ++z)
        for (int x = 0; x < w; ++x) {
            if (sea(x, z) || mass[size_t(z) * w + x] >= 0) continue;
            const int id = int(sizes.size());
            size_t n = 0;
            stack.push_back(z * w + x); mass[size_t(z) * w + x] = id;
            while (!stack.empty()) {
                const int at = stack.back(); stack.pop_back(); ++n;
                const int cx = at % w, cz = at / w;
                const int nb[4][2] = {{cx - 1, cz}, {cx + 1, cz}, {cx, cz - 1}, {cx, cz + 1}};
                for (const auto& q : nb) {
                    if (q[0] < 0 || q[1] < 0 || q[0] >= w || q[1] >= h || sea(q[0], q[1])) continue;
                    int& slot = mass[size_t(q[1]) * w + q[0]];
                    if (slot < 0) { slot = id; stack.push_back(q[1] * w + q[0]); }
                }
            }
            sizes.push_back(n);
        }
    size_t big = 0, largest = 0;   // masses of a section's worth (256 cells) or more
    for (size_t n : sizes) { big += n >= 256; largest = std::max(largest, n); }
    std::map<int, int> startMass;
    for (auto [x, z] : r.starts) ++startMass[mass[size_t(z) * w + x]];
    // The relief: the land's commonest height, and how far the land strays from it.
    size_t counts[256] = {};
    size_t landCells = 0;
    for (int z = 0; z < h; ++z)
        for (int x = 0; x < w; ++x)
            if (!sea(x, z)) { ++counts[m.heights[size_t(z) * w + x]]; ++landCells; }
    const int mode = int(std::max_element(counts, counts + 256) - counts);
    uint64_t stray = 0; size_t rough = 0;
    int lo = 255, hi = 0;
    for (int v = 0; v < 256; ++v) {
        if (!counts[v]) continue;
        stray += uint64_t(std::abs(v - mode)) * counts[v];
        if (std::abs(v - mode) > 10) rough += counts[v];
    }
    for (auto v : m.heights) { lo = std::min(lo, int(v)); hi = std::max(hi, int(v)); }
    std::printf("sea: level %d, %zu cells (%.1f%%), %.1f%% of the map edge\n", int(m.seaLevel), seaCells,
                100.0 * double(seaCells) / double(cells), edgeCells ? 100.0 * double(edgeSea) / double(edgeCells) : 0.0);
    std::printf("land: %zu masses (%zu of 256+ cells), the largest %.1f%% of the land; starts on %zu of them\n", sizes.size(),
                big, landCells ? 100.0 * double(largest) / double(landCells) : 0.0, startMass.size());
    std::printf("relief: heights %d..%d, land at %d, mean stray %.2f, %.1f%% of the land over 10 from it\n", lo, hi, mode,
                landCells ? double(stray) / double(landCells) : 0.0, landCells ? 100.0 * double(rough) / double(landCells) : 0.0);
    std::map<std::string, int> byName;
    size_t total = 0;
    for (auto f : m.features)
        if (f != 0xFFFF && f < m.featureNames.size()) { ++byName[m.featureNames[f]]; ++total; }
    std::printf("features: %zu", total);
    for (const auto& [name, n] : byName) std::printf(" %s:%d", name.c_str(), n);
    std::printf("\nstarts:");
    for (auto [x, z] : r.starts) std::printf(" %d,%d", x, z);
    std::printf("\n");
}

// Seams: how a random map's joins show. The colour step (|dR| + |dG| + |dB|, palette RGB)
// across the border of two neighbouring 32 px blocks is taken between the 4 x 4 pixel
// squares either side of it, eight along the border (averages, so the texture's own
// grain counts little), and averaged over a line of 16 blocks; a line's excess is its
// step less the mean of the two parallel lines two blocks either side (the art's own
// contrast there: a shore, a road). Lines along the 16-block borders the sections and
// pieces meet on (piece borders) are set against those through the middle of every
// piece, where the source art runs on (inside). Printed: each kind's mean excess and
// 90th percentile, and the share of piece borders whose excess passes nine in ten
// inside lines' -- about 10% when the joins are as quiet as the art itself.
void seams(const ta::tnt::Map& m, const std::vector<uint8_t>& pal) {
    if (pal.size() < 1024 || m.blocksX < 32 || m.blocksY < 32) return;
    // The colour sum (x16) of the 4 x 4 square at (x, y) of a block.
    const auto square = [&](int bx, int by, int x, int y, int c) {
        const uint16_t t = m.tileIndex[size_t(by) * m.blocksX + bx];
        int s = 0;
        for (int dy = 0; dy < 4; ++dy)
            for (int dx = 0; dx < 4; ++dx) s += pal[size_t(m.tileGfx[size_t(t) * 1024 + size_t(y + dy) * 32 + x + dx]) * 4 + c];
        return s;
    };
    // The step across the east (or south) border of block (bx, by).
    const auto stepAt = [&](int bx, int by, bool south) {
        int s = 0;
        for (int k = 0; k < 8; ++k)
            for (int c = 0; c < 3; ++c)
                s += south ? std::abs(square(bx, by, k * 4, 28, c) - square(bx, by + 1, k * 4, 0, c))
                           : std::abs(square(bx, by, 28, k * 4, c) - square(bx + 1, by, 0, k * 4, c));
        return double(s) / 16.0 / 8.0;
    };
    std::vector<double> lines[2];   // 0 inside, 1 piece borders
    const auto lineX = [&](int X, int z0) {   // the step across the border west of column X
        double s = 0;
        for (int by = z0; by < z0 + 16; ++by) s += stepAt(X - 1, by, false);
        return s / 16;
    };
    const auto lineZ = [&](int Z, int x0) {
        double s = 0;
        for (int bx = x0; bx < x0 + 16; ++bx) s += stepAt(bx, Z - 1, true);
        return s / 16;
    };
    for (int off : {8, 16})
        for (int X = off; X + 2 < m.blocksX; X += 16)
            for (int z0 = 0; z0 + 16 <= m.blocksY; z0 += 16)
                lines[off == 16].push_back(lineX(X, z0) - (lineX(X - 2, z0) + lineX(X + 2, z0)) / 2);
    for (int off : {8, 16})
        for (int Z = off; Z + 2 < m.blocksY; Z += 16)
            for (int x0 = 0; x0 + 16 <= m.blocksX; x0 += 16)
                lines[off == 16].push_back(lineZ(Z, x0) - (lineZ(Z - 2, x0) + lineZ(Z + 2, x0)) / 2);
    double mean[2] = {}, p90[2] = {};
    for (int k = 0; k < 2; ++k) {
        if (lines[k].empty()) return;
        for (double v : lines[k]) mean[k] += v;
        mean[k] /= double(lines[k].size());
        std::vector<double> sorted = lines[k];
        std::sort(sorted.begin(), sorted.end());
        p90[k] = sorted[sorted.size() * 9 / 10];
    }
    size_t loud = 0;
    for (double v : lines[1]) loud += v > p90[0];
    std::printf("seams: excess at piece borders %.2f (p90 %.2f), inside %.2f (p90 %.2f), %.1f%% of borders over the inside p90\n",
                mean[1], p90[1], mean[0], p90[0], 100.0 * double(loud) / double(lines[1].size()));
}
}  // namespace

int main(int argc, char** argv) {
    const bool byId = argc >= 4 && !std::strcmp(argv[2], "--id");
    if (argc < 4) {
        std::fprintf(stderr, "usage: tagen <install-dir> <world 0-14> <out.png|-> [seed] [cells] [key=value ...]\n"
                             "       tagen <install-dir> --id <map id> [out.png]\n");
        return 2;
    }
    try {
        auto vfs = ta::hpi::mountRetailRoot(argv[1]);
        ta::mapgen::Params p;
        std::string out;
        if (byId) {
            p = ta::mapgen::parseMapId(argv[3]);
            if (argc > 4) out = argv[4];
        } else {
            p.mapType = uint8_t(std::atoi(argv[2]));
            out = argv[3];
            p.players = 4;
            int positional = 0;
            for (int i = 4; i < argc; ++i) {
                const std::string arg = argv[i];
                const auto eq = arg.find('=');
                if (eq != std::string::npos) {
                    if (!setField(p, arg.substr(0, eq), std::atol(arg.c_str() + eq + 1))) {
                        std::fprintf(stderr, "tagen: unknown recipe field %s\n", arg.c_str());
                        return 2;
                    }
                } else if (positional++ == 0) p.seed = uint64_t(std::atoll(argv[i]));
                else p.widthCells = p.heightCells = uint16_t(std::atoi(argv[i]));
            }
        }
        const auto r = ta::mapgen::generate(p, vfs);
        std::printf("map %dx%d cells, %d tiles, %zu feature types, %zu starts\nid %s\nhash %016llx\n", r.map.width,
                    r.map.height, r.map.tileCount, r.map.featureNames.size(), r.starts.size(),
                    ta::mapgen::encodeMapId(p).c_str(), static_cast<unsigned long long>(hash(r)));
        stats(r);
        seams(r.map, vfs.tryRead("palettes/palette.pal").value_or(std::vector<uint8_t>{}));
        if (!out.empty() && out != "-") {
            ta::terrain::Compositor comp(vfs);
            auto img = comp.renderMap(r.map);
            ta::png::write(out.c_str(), img.width, img.height, img.rgba);
        }
    } catch (const std::exception& e) {
        std::fprintf(stderr, "tagen: %s\n", e.what());
        return 1;
    }
    return 0;
}
