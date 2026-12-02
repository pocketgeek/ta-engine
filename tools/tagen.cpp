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
