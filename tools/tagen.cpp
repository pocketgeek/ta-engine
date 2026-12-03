// tagen <install-dir> <world 0-14> <out.png|-> [seed] [cells] [key=value ...]
// tagen <install-dir> --id <map id> [out.png]
//
// Build a TA random map (tnt/mapgen_ta.cpp); render it through the terrain compositor
// when an output file is named ("-" for none); print the map id the game accepts as a
// map name, the map's hash (as mapgen_test folds it) and what the recipe's sliders
// change: the sea (its share, how much of the map edge it holds, the separate land
// masses), the relief and the features by name.
// key=value sets a recipe field: players, w, h (cells), hills, water, shoreline, islands,
// metal, trees, rocks, ver (the recipe version: 17, or 16, 15, 14, 13, 12, 11 or 10 for the map an older build made).
// --marks (anywhere after the install): the picture outlines every feature's footprint
// (red a blocking one, cyan the rest) and crosses the starts.
#include "hpi/hpi.h"
#include "tdf/tdf.h"
#include "terrain/terrain.h"
#include "util/virtualpath.h"
#include "tnt/mapgen.h"
#include "util/png.h"

#include <algorithm>
#include <array>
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

// --marks: every feature's footprint outlined on the picture (16 px a cell), red when
// it blocks, cyan when not; each start crossed in white.
void mark(const ta::hpi::Vfs& vfs, const ta::mapgen::Result& r, ta::jpeg::Image& img) {
    struct Def { int fx = 1, fz = 1; bool blocks = false; };
    std::map<std::string, Def> defs;
    const auto lower = [](std::string s) {
        for (char& c : s) c = char(std::tolower(static_cast<unsigned char>(c)));
        return s;
    };
    for (const auto& path : vfs.list("features")) {
        if (ta::vpath::extension(path) != ".tdf") continue;
        try {
            const auto b = vfs.read(path);
            const auto root = ta::tdf::parseText(std::string(b.begin(), b.end()), path);
            for (const auto& name : root.childOrder)
                if (const ta::tdf::Node* f = root.child(name))
                    // The whole footprint, as the generator carries it and the sim installs it.
                    defs.emplace(lower(name), Def{std::clamp(f->intOr("footprintx", 1), 1, 64),
                                                  std::clamp(f->intOr("footprintz", 1), 1, 64), f->numberOr("blocking", 0) != 0});
        } catch (const std::exception&) {}
    }
    const auto px = [&](int x, int y, uint8_t cr, uint8_t cg, uint8_t cb) {
        if (x < 0 || y < 0 || x >= img.width || y >= img.height) return;
        uint8_t* q = img.rgba.data() + (size_t(y) * size_t(img.width) + size_t(x)) * 4;
        q[0] = cr; q[1] = cg; q[2] = cb; q[3] = 255;
    };
    const auto& m = r.map;
    for (int z = 0; z < m.height; ++z)
        for (int x = 0; x < m.width; ++x) {
            const uint16_t f = m.features[size_t(z) * size_t(m.width) + size_t(x)];
            if (f >= m.featureNames.size()) continue;
            const auto it = defs.find(lower(m.featureNames[f]));
            const Def d = it == defs.end() ? Def{} : it->second;
            const uint8_t cr = d.blocks ? 255 : 0, cg = d.blocks ? 40 : 230, cb = d.blocks ? 40 : 255;
            const int x0 = x * 16, y0 = z * 16, x1 = (x + d.fx) * 16 - 1, y1 = (z + d.fz) * 16 - 1;
            for (int i = x0; i <= x1; ++i) { px(i, y0, cr, cg, cb); px(i, y1, cr, cg, cb); }
            for (int i = y0; i <= y1; ++i) { px(x0, i, cr, cg, cb); px(x1, i, cr, cg, cb); }
        }
    for (const auto& [sx, sz] : r.starts)
        for (int k = -40; k <= 40; ++k)
            for (int t = -1; t <= 1; ++t) {
                px(sx * 16 + k, sz * 16 + t, 255, 255, 255);
                px(sx * 16 + t, sz * 16 + k, 255, 255, 255);
            }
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
    // The shore's straightness: the cell edges between land and sea, and the share of
    // them in straight runs (one line, unbroken) of 24 cells or more -- a coast along
    // the 32-cell grid, or a piece's edge, rather than the art's own shore.
    size_t shoreEdges = 0, straight = 0;
    for (int dir = 0; dir < 2 && m.seaLevel > 0; ++dir) {   // 0: edges between x-1 and x; 1: between z-1 and z
        const int lines = dir ? h : w, along = dir ? w : h;
        for (int l = 1; l < lines; ++l) {
            int run = 0;
            for (int k = 0; k <= along; ++k) {
                bool edge = false;
                if (k < along) {
                    const bool a = dir ? sea(k, l - 1) : sea(l - 1, k), b = dir ? sea(k, l) : sea(l, k);
                    edge = a != b;
                }
                if (edge) { ++run; ++shoreEdges; continue; }
                if (run >= 24) straight += size_t(run);
                run = 0;
            }
        }
    }
    std::printf("shore: %zu cell edges, %.1f%% in straight runs of 24+\n", shoreEdges,
                shoreEdges ? 100.0 * double(straight) / double(shoreEdges) : 0.0);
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
    // The same in bands, as wide as the re-cut moves a join (recipe 15 three blocks, 16
    // four): per row (column) the largest step across any block border within four of
    // the line, averaged over the line's 16 rows; no reference lines (they would lie in
    // the band). Piece-border bands against the bands through the middle of every piece
    // (the two share their outermost border); the share of border bands over nine in
    // ten middle ones.
    constexpr int kB = 4;
    std::vector<double> bands[2];
    const auto bandX = [&](int X, int z0) {   // borders west of columns X - kB .. X + kB
        double s = 0;
        for (int by = z0; by < z0 + 16; ++by) {
            double mx = 0;
            for (int b = X - kB; b <= X + kB; ++b) mx = std::max(mx, stepAt(b - 1, by, false));
            s += mx;
        }
        return s / 16;
    };
    const auto bandZ = [&](int Z, int x0) {
        double s = 0;
        for (int bx = x0; bx < x0 + 16; ++bx) {
            double mx = 0;
            for (int b = Z - kB; b <= Z + kB; ++b) mx = std::max(mx, stepAt(bx, b - 1, true));
            s += mx;
        }
        return s / 16;
    };
    for (int off : {8, 16}) {
        for (int X = off; X + kB < m.blocksX; X += 16)
            if (X - kB >= 1)
                for (int z0 = 0; z0 + 16 <= m.blocksY; z0 += 16) bands[off == 16].push_back(bandX(X, z0));
        for (int Z = off; Z + kB < m.blocksY; Z += 16)
            if (Z - kB >= 1)
                for (int x0 = 0; x0 + 16 <= m.blocksX; x0 += 16) bands[off == 16].push_back(bandZ(Z, x0));
    }
    double bmean[2] = {}, bp90 = 0;
    for (int k = 0; k < 2; ++k) {
        if (bands[k].empty()) return;
        for (double v : bands[k]) bmean[k] += v;
        bmean[k] /= double(bands[k].size());
    }
    std::vector<double> sorted = bands[0];
    std::sort(sorted.begin(), sorted.end());
    bp90 = sorted[sorted.size() * 9 / 10];
    size_t bloud = 0;
    for (double v : bands[1]) bloud += v > bp90;
    // Lawn: blocks whose tile is green on average (G over 1.25 times R and B, over 50).
    size_t green = 0;
    for (const uint16_t t : m.tileIndex) {
        int c[3] = {};
        for (int i = 0; i < 1024; ++i)
            for (int k = 0; k < 3; ++k) c[k] += pal[size_t(m.tileGfx[size_t(t) * 1024 + size_t(i)]) * 4 + size_t(k)];
        green += c[1] * 4 > c[0] * 5 && c[1] * 4 > c[2] * 5 && c[1] > 50 * 1024;
    }
    std::printf("green: %zu of %zu blocks\n", green, m.tileIndex.size());
    // The sea as drawn: a block is deep water when its tile's mean colour is within 40
    // (|dR| + |dG| + |dB|) of the median tile over blocks whose heights all lie 12 or more
    // under the sea level. The block edges between deep water and the rest, and the
    // share of them in straight runs of six blocks (192 px) or more.
    if (m.seaLevel > 12) {
        std::vector<std::array<int, 3>> mean(m.tileGfx.size() / 1024);
        for (size_t t = 0; t < mean.size(); ++t)
            for (int k = 0; k < 3; ++k) {
                int sum = 0;
                for (int i = 0; i < 1024; ++i) sum += pal[size_t(m.tileGfx[t * 1024 + size_t(i)]) * 4 + size_t(k)];
                mean[t][size_t(k)] = sum / 1024;
            }
        std::vector<int> ch[3];
        for (int by = 0; by < m.blocksY; ++by)
            for (int bx = 0; bx < m.blocksX; ++bx) {
                bool deep = true;
                for (int j = 0; j < 2; ++j)
                    for (int i = 0; i < 2; ++i) deep = deep && m.heights[size_t(by * 2 + j) * m.width + bx * 2 + i] + 12 <= m.seaLevel;
                if (deep)
                    for (int k = 0; k < 3; ++k) ch[k].push_back(mean[m.tileIndex[size_t(by) * m.blocksX + bx]][size_t(k)]);
            }
        if (!ch[0].empty()) {
            int ref[3];
            for (int k = 0; k < 3; ++k) {
                std::nth_element(ch[k].begin(), ch[k].begin() + long(ch[k].size() / 2), ch[k].end());
                ref[k] = ch[k][ch[k].size() / 2];
            }
            const auto water = [&](int bx, int by) {
                const auto& c = mean[m.tileIndex[size_t(by) * m.blocksX + bx]];
                return std::abs(c[0] - ref[0]) + std::abs(c[1] - ref[1]) + std::abs(c[2] - ref[2]) <= 40;
            };
            size_t edges = 0, straight = 0, onJoin = 0;
            for (int dir = 0; dir < 2; ++dir) {
                const int lines = dir ? m.blocksY : m.blocksX, along = dir ? m.blocksX : m.blocksY;
                for (int l = 1; l < lines; ++l) {
                    int run = 0;
                    for (int k = 0; k <= along; ++k) {
                        const bool edge = k < along && (dir ? water(k, l - 1) != water(k, l) : water(l - 1, k) != water(l, k));
                        if (edge) { ++run; ++edges; continue; }
                        if (run >= 6) { straight += size_t(run); onJoin += std::min(l % 16, 16 - l % 16) <= 4 ? size_t(run) : 0; }
                        run = 0;
                    }
                }
            }
            std::printf("drawn shore: %zu block edges, %.1f%% in straight runs of 6+ (%.1f%% within four blocks of a piece border)\n", edges,
                        edges ? 100.0 * double(straight) / double(edges) : 0.0, edges ? 100.0 * double(onJoin) / double(edges) : 0.0);
        }
    }
    std::printf("bands: piece borders %.2f, inside %.2f (p90 %.2f), %.1f%% of borders over the inside p90\n", bmean[1], bmean[0],
                bp90, 100.0 * double(bloud) / double(bands[1].size()));
}
}  // namespace

int main(int argc, char** argv) {
    bool marks = false;
    for (int i = 2; i < argc; ++i)
        if (!std::strcmp(argv[i], "--marks")) {
            marks = true;
            for (int j = i; j + 1 < argc; ++j) argv[j] = argv[j + 1];
            --argc;
            break;
        }
    const bool byId = argc >= 4 && !std::strcmp(argv[2], "--id");
    if (argc < 4) {
        std::fprintf(stderr, "usage: tagen <install-dir> <world 0-14> <out.png|-> [seed] [cells] [key=value ...] [--marks]\n"
                             "       tagen <install-dir> --id <map id> [out.png] [--marks]\n");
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
            if (marks) mark(vfs, r, img);
            ta::png::write(out.c_str(), img.width, img.height, img.rgba);
        }
    } catch (const std::exception& e) {
        std::fprintf(stderr, "tagen: %s\n", e.what());
        return 1;
    }
    return 0;
}
