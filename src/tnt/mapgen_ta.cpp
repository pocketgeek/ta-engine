// Random maps for Total Annihilation data: assembled from the world's terrain
// sections (worlds.hpi sections/<world>/**/*.sct, the retail map editor's prefab
// pieces). TotalA.exe itself has no random maps; this is the engine's feature,
// built only from retail art.
//
// SCT v2 (checked on the shipped sections): u32 version 2, u32 -> minimap,
// u32 tile count, u32 -> tiles (count x 1024), u32 width, u32 height (32px blocks),
// u32 -> data: u16 tile index per block, then 8 bytes per 16px cell (byte 0 the
// height). SCT v3 (worlds.hpi's Metal sections) is the same but for 4 bytes per
// cell: the height, the u16 feature (0xffff none), 0. Both are parsed by
// tnt::Map::loadSct. A section family that shares
// one border height tiles seamlessly.
//
// Three recipe versions are built. Version 12 is this build's: integer arithmetic
// throughout (every peer rolls the same map from the id, whatever its libm), the
// SHORELINE and ISLANDS sliders, only the sliders the world has (worldHas), each
// slider's part rolled from its own stream (so one slider does not reshuffle another's
// work), ISLANDS graded at every size, and on Lava -- whose sea is blocked -- a ground
// route between the starts. Versions 11 and 10 are what older builds wrote into ids
// that saved rooms, settings and map recipes still hold: their branches below are
// those builds' code as it stood (version 10's doubles and libm calls included), so
// such an id builds the map it always did. Change a v10 or v11 branch and every stored
// map of that version changes with it.
//
// Version 13 builds the six section worlds exactly as version 12 (every branch of its
// own is under `harvested`, a world past Lava, which only version 13 has) and adds the
// nine harvested worlds: their pieces (mapgen_harvest.h) are 16 x 16 block sections
// cut from the install's shipped maps, laid by the same corner patterns. Where a
// section family was authored to join, pieces cut from different maps were not, so a
// harvested world picks each coarse cell's piece among candidates by how well its
// edges meet the neighbours already laid (heights and tile brightness), lays a whole
// land piece on every land cell (shipped art is not a tileable texture), smooths the
// sea-side seams, keeps tiles through a content interner (one copy of a tile however
// many maps it came from) and places its world's own features, vents included.
//
// Version 14 builds every map as version 13 did but Urban's: its METAL is Green's ore
// patches, as Urban's shipped skirmish maps (Eastside Westside, Town & Country) lay
// Green's RockMetal, where version 13 laid its cars and trucks -- reclaimable scrap
// worth 20 to 35 metal each, which stamps no ore an extractor could mine.
#include "tnt/mapgen.h"

#include "hpi/hpi.h"
#include "tdf/tdf.h"
#include "tnt/mapgen_harvest.h"
#include "util/virtualpath.h"

#include <algorithm>
#include <climits>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <map>
#include <memory>
#include <random>

namespace ta::mapgen {

namespace {

// Draws that are the same on every standard library: the std distributions are
// implementation-defined, and every peer rolls the map from its recipe.
uint64_t roll(std::mt19937_64& rng, uint64_t n) { return n ? rng() % n : 0; }
int rollIn(std::mt19937_64& rng, int lo, int hi) { return hi < lo ? lo : lo + int(roll(rng, uint64_t(hi - lo + 1))); }
double roll01(std::mt19937_64& rng) { return double(rng() >> 11) * 0x1p-53; }   // version 10 only

// Version 11's sine and cosine: the angle in 1/65536 of a turn, the result times
// 16384, from a quarter-wave table (64 steps, interpolated) -- no libm, so the same
// on every peer.
int isin(uint32_t turn) {
    static const int16_t kQuarter[65] = {
        0, 402, 804, 1205, 1606, 2006, 2404, 2801, 3196, 3590, 3981, 4370, 4756, 5139, 5520, 5897, 6270,
        6639, 7005, 7366, 7723, 8076, 8423, 8765, 9102, 9434, 9760, 10080, 10394, 10702, 11003, 11297, 11585,
        11866, 12140, 12406, 12665, 12916, 13160, 13395, 13623, 13842, 14053, 14256, 14449, 14635, 14811, 14978, 15137,
        15286, 15426, 15557, 15679, 15791, 15893, 15986, 16069, 16143, 16207, 16261, 16305, 16340, 16364, 16379, 16384};
    turn &= 0xFFFF;
    const uint32_t quarter = turn >> 14, into = turn & 0x3FFF;
    const uint32_t pos = quarter & 1 ? 16384 - into : into;   // the second and fourth quarters run back
    const uint32_t i = pos >> 8;
    const int v = i >= 64 ? kQuarter[64] : kQuarter[i] + (kQuarter[i + 1] - kQuarter[i]) * int(pos & 255) / 256;
    return quarter & 2 ? -v : v;
}
int icos(uint32_t turn) { return isin(turn + 16384); }

// A world feature the generator may place (features/<world>/*.tdf).
struct Feat { std::string name; int fx = 1, fz = 1; bool blocks = false; };

struct Sct {
    int w = 0, h = 0;                 // blocks
    std::vector<uint8_t> tiles;       // count * 1024
    std::vector<uint16_t> tileMap;    // w*h
    std::vector<uint8_t> heights;     // (2w)*(2h)
    int border = -1;                  // the common border height, or -1
    int ground = 0;                   // mean colour index of the corner tile / 16 (ground texture)
};

bool parseSct(const std::vector<uint8_t>& d, Sct& s, const std::vector<uint8_t>& pal) {
    tnt::Map m;
    try { m = tnt::Map::loadSct(d); } catch (const std::exception&) { return false; }   // v2 and v3
    // A section without tiles loads (the Cartographer stamps heights from one) but
    // has no ground to lay: its tile map's zeros would index an empty tile array.
    if (m.tileCount <= 0 || m.blocksX <= 0 || m.blocksY <= 0 ||
        m.blocksX > 64 || m.blocksY > 64 || m.tileCount > 4096) return false;
    const uint32_t w = uint32_t(m.blocksX), h = uint32_t(m.blocksY);
    s.w = m.blocksX; s.h = m.blocksY;
    s.tiles = std::move(m.tileGfx);
    s.tileMap = std::move(m.tileIndex);
    s.heights = std::move(m.heights);
    if (s.tileMap.size() != size_t(w) * h || s.heights.size() != size_t(w) * h * 4 ||
        s.tiles.size() != size_t(m.tileCount) * 1024)
        return false;
    for (const uint16_t t : s.tileMap)
        if (t >= m.tileCount) return false;
    // Border height: the edge's most common height when every edge cell is within
    // 6 of it (sections are authored to join at one level, give or take a step;
    // Lava's land pieces join between 43 and 49).
    const int cw = int(w) * 2, ch = int(h) * 2;
    std::vector<int> edge;
    for (int x = 0; x < cw; ++x) { edge.push_back(s.heights[size_t(x)]); edge.push_back(s.heights[size_t((ch - 1) * cw + x)]); }
    for (int z = 0; z < ch; ++z) { edge.push_back(s.heights[size_t(z * cw)]); edge.push_back(s.heights[size_t(z * cw + cw - 1)]); }
    int counts[256] = {};
    for (int e : edge) ++counts[e];
    const int b = int(std::max_element(counts, counts + 256) - counts);
    bool ok = true;
    for (int e : edge) if (std::abs(e - b) > 6) { ok = false; break; }
    s.border = ok ? b : -1;
    {   // The ground texture the section joins with: its corner tile's mean
        // luminance through the game palette, in steps of 24.
        const size_t t = s.tileMap[0];
        uint32_t sum = 0;
        for (int i = 0; i < 1024; ++i) {
            const size_t c = size_t(s.tiles[t * 1024 + size_t(i)]) * 4;
            sum += pal.size() >= 1024 ? (uint32_t(pal[c]) * 3 + uint32_t(pal[c + 1]) * 6 + uint32_t(pal[c + 2])) / 10
                                      : s.tiles[t * 1024 + size_t(i)];
        }
        s.ground = int(sum / 1024 / 24);
    }
    return true;
}

// The engine's six world slots onto TA's section and feature folders.
// seaShare: with WATER, the sea level's share of the way from the sea floor to the
// land, as the world's shipped maps hold it (Green Planet 75 under land at 84,
// Red Planet about 50 under 85, Archipelago 84 under 86, Lava 23 under 43).
struct TaWorld { const char* sections; const char* features; const char* planet; int sea; int seaShare; };
// The harvested worlds (no sections) take their pieces from mapgen_harvest.cpp.
const TaWorld kTaWorlds[kMapTypes] = {
    {"greenworld", "green", "Green Planet", 0, 89},
    {"mars", "mars", "Red Planet", 0, 62},
    {"archipelago", "archi", "Archipelago", 0, 97},
    {"metal", "metal", "Metal", 0, 85},
    {"moon", "moon", "Moon", 0, 85},
    {"lava", "lava", "Lava", 0, 53},
    {nullptr, "acid", "Acid", 0, 0},
    {nullptr, "crystal", "Crystal", 0, 0},
    {nullptr, "desert", "Desert", 0, 0},
    {nullptr, "ice", "Ice", 0, 0},
    {nullptr, "lush", "Lush", 0, 0},
    {nullptr, "slate", "Slate", 0, 0},
    {nullptr, "urban", "Urban", 0, 0},
    {nullptr, "water", "Water World", 0, 0},
    {nullptr, "wetdesert", "Wet Desert", 0, 0},
};

// A category in a ';'-separated list (lowercased, exact).
bool inList(const char* list, const std::string& cat) {
    if (!list) return false;
    std::string s(list);
    size_t at = 0;
    while (at <= s.size()) {
        const size_t end = std::min(s.find(';', at), s.size());
        if (s.compare(at, end - at, cat) == 0 && end - at == cat.size()) return true;
        at = end + 1;
    }
    return false;
}

}  // namespace

bool taSectionsAvailable(const hpi::Vfs& vfs) {
    for (const auto& p : vfs.list("sections"))
        if (ta::vpath::extension(p) == ".sct") return true;
    return false;
}

const char* taPlanetFor(uint8_t world) { return kTaWorlds[world < kMapTypes ? world : 0].planet; }

std::vector<std::string> assetPaths(const hpi::Vfs& vfs) {
    std::vector<std::string> paths;
    for (const auto& w : kTaWorlds)
        if (w.sections)   // the harvested worlds have none
            for (const auto& path : vfs.list(std::string("sections/") + w.sections))
                if (ta::vpath::extension(path) == ".sct") paths.push_back(path);
    if (vfs.has("palettes/palette.pal")) paths.push_back("palettes/palette.pal");
    std::sort(paths.begin(), paths.end());
    paths.erase(std::unique(paths.begin(), paths.end()), paths.end());
    return paths;
}

namespace {

// One map from the recipe. `relax` is 0 for the recipe as it is; a version-12 Lava
// map whose starts the lava or the hills cut apart is built again with 1 (no hills)
// and then 2 (no lava, no hills, no rocks: flat open ground). `joined` says whether
// every start reaches the first over the ground (always true where it is not asked:
// other worlds, older versions, a map without lava; a harvested world's map asks it
// when it has no sea, and is built again the same way, without its trees at 2).
Result build(const Params& p, const hpi::Vfs& vfs, int relax, bool& joined) {
    joined = true;
    const TaWorld& W = kTaWorlds[p.mapType < kMapTypes ? p.mapType : 0];
    const bool v10 = p.formatVer == 10, v11 = p.formatVer == 11, v12 = !v10 && !v11;
    // A harvested world (only versions 13 and 14 have one): every branch of its own is
    // keyed by this, so they build the section worlds as version 12 did.
    const harvest::WorldRules* HW = harvest::rules(p.mapType);
    const bool harvested = HW != nullptr;
    // The sliders: a version-11 or -12 recipe reads only its world's (a hidden one is
    // not a way to make another map), by that version's table; version 10 read every
    // byte it had on every world.
    const auto slider = [&](Slider s, int absent) {
        return v10 || worldHas(p.mapType, s, p.formatVer) ? int(sliderValue(p, s)) : absent;
    };
    const int hillsV = relax >= 1 ? 0 : slider(Slider::Hills, 128);
    const int waterV = relax >= 2 ? 0 : slider(Slider::Water, harvested ? HW->seaAbsent : 0);
    const int metalV = slider(Slider::Metal, 128);
    const int treesV = harvested && relax >= 2 ? 0 : slider(Slider::Trees, 0), rocksV = relax >= 2 ? 0 : slider(Slider::Rocks, 0);
    const int shoreV = v10 ? 128 : slider(Slider::Shoreline, 128), islandsV = v10 ? 0 : slider(Slider::Islands, 0);
    // Version 12 rolls each part of the map from a stream of its own, so a slider
    // changes its part and leaves the others as they were.
    const auto stream = [&](uint64_t salt) { return std::mt19937_64(p.seed ^ salt); };
    // A section for a coarse cell, the same whatever was laid before it (version 12).
    const auto pickAt = [&](int x, int z, size_t n) {
        uint64_t v = (p.seed ^ 0x5ec7105ULL) + (uint64_t(uint32_t(x)) << 32 | uint32_t(z)) * 0x9E3779B97F4A7C15ULL;
        v ^= v >> 30; v *= 0xBF58476D1CE4E5B9ULL; v ^= v >> 27; v *= 0x94D049BB133111EBULL; v ^= v >> 31;
        return size_t(v % n);
    };
    std::vector<Sct> all;
    std::vector<uint8_t> pal;
    try { pal = vfs.read("palettes/palette.pal"); } catch (...) {}
    // A harvested world: its pieces, from a few of its maps (the donors), as 16 x 16
    // block sections whose tile map indexes `donorTile` (every donor's tiles in turn).
    std::shared_ptr<const harvest::Library> lib;
    std::vector<std::shared_ptr<const tnt::Map>> donors;   // kept while the map is built
    std::vector<const uint8_t*> donorTile;                   // 1024 pixels each
    std::vector<const harvest::Piece*> piece;                // per `all` entry
    if (!harvested) {
        for (const auto& path : vfs.list(std::string("sections/") + W.sections)) {
            if (ta::vpath::extension(path) != ".sct") continue;
            Sct s;
            try { if (parseSct(vfs.read(path), s, pal)) all.push_back(std::move(s)); } catch (...) {}
        }
    } else {
        lib = harvest::library(p.mapType, vfs);
        // The donors: the world's maps in an order the seed draws, taken while their
        // tiles fit the map's budget (a tile index is 16 bits; the largest shipped map
        // has 11445) until there are four with 32 land pieces among them; then for
        // each kind of piece the recipe may lay that none of them has, the first map
        // in that order with one, while it fits.
        constexpr int kTileBudget = 16384;
        const size_t nd = lib->donors.size();
        std::vector<std::pair<uint64_t, size_t>> order;
        for (size_t d = 0; d < nd; ++d) {
            uint64_t v = (p.seed ^ 0xd0d0'4ee5ULL) + uint64_t(d + 1) * 0x9E3779B97F4A7C15ULL;
            v ^= v >> 30; v *= 0xBF58476D1CE4E5B9ULL; v ^= v >> 27; v *= 0x94D049BB133111EBULL; v ^= v >> 31;
            order.push_back({v, d});
        }
        std::sort(order.begin(), order.end());
        std::vector<size_t> chosen;
        int tiles = 0;
        size_t landPieces = 0;
        std::vector<size_t> landOf(nd, 0);
        for (const harvest::Piece& pc : lib->pieces) landOf[pc.donor] += pc.cls == harvest::LandFlat || pc.cls == harvest::LandHilly;
        for (const auto& [key, d] : order) {
            if (chosen.size() >= 4 && landPieces >= 32) break;
            if (tiles + lib->donors[d].usedTiles > kTileBudget) continue;
            chosen.push_back(d);
            tiles += lib->donors[d].usedTiles;
            landPieces += landOf[d];
        }
        const auto has = [&](auto test) {
            for (size_t d : chosen) if (test(lib->donors[d])) return true;
            return false;
        };
        const auto complete = [&](auto test) {
            if (has(test)) return;
            for (const auto& [key, d] : order)
                if (test(lib->donors[d]) && tiles + lib->donors[d].usedTiles <= kTileBudget &&
                    std::find(chosen.begin(), chosen.end(), d) == chosen.end()) {
                    chosen.push_back(d);
                    tiles += lib->donors[d].usedTiles;
                    return;
                }
        };
        for (const int cls : {harvest::LandFlat, harvest::LandHilly, harvest::SeaOpen, harvest::SeaIsle})
            complete([cls](const harvest::Donor& d) { return (d.classes >> cls & 1) != 0; });
        for (const int pt : {3, 5, 10, 12, 1, 2, 4, 8, 7, 11, 13, 14})
            complete([pt](const harvest::Donor& d) { return (d.patterns >> pt & 1) != 0; });
        std::sort(chosen.begin(), chosen.end());
        // Only the tiles the chosen donors' pieces use go into `donorTile` (the
        // usedTiles the budget counts), each donor's in its own tile order: a whole
        // donor's tiles would pass 16 bits (Lush's maps average some 5100 tiles, and
        // reaching 32 land pieces takes ten of them). The map's tiles are interned by
        // content as the pieces are laid, so this numbering leaves the map as it is.
        std::vector<std::vector<int32_t>> local(nd);   // per chosen donor: its tile -> donorTile index, or -1
        for (size_t d : chosen) {
            donors.push_back(harvest::donorMap(vfs, *lib, uint16_t(d)));
            local[d].assign(size_t(donors.back()->tileCount), -1);
        }
        for (const harvest::Piece& pc : lib->pieces)
            if (!local[pc.donor].empty())
                for (const uint16_t t : pc.tiles) local[pc.donor][t] = 0;   // used
        for (size_t k = 0; k < chosen.size(); ++k)
            for (size_t t = 0; t < local[chosen[k]].size(); ++t)
                if (local[chosen[k]][t] >= 0) {
                    local[chosen[k]][t] = int32_t(donorTile.size());
                    donorTile.push_back(donors[k]->tileGfx.data() + t * 1024);
                }
        if (donorTile.size() > 65535) throw std::runtime_error("random map: too many source tiles");
        for (const harvest::Piece& pc : lib->pieces) {
            if (!std::binary_search(chosen.begin(), chosen.end(), size_t(pc.donor))) continue;
            Sct s;
            s.w = s.h = 16;
            s.tileMap.resize(256);
            for (size_t i = 0; i < 256; ++i) s.tileMap[i] = uint16_t(local[pc.donor][pc.tiles[i]]);
            s.heights.assign(pc.heights.begin(), pc.heights.end());
            s.border = lib->land;
            s.ground = pc.ground;
            all.push_back(std::move(s));
            piece.push_back(&pc);
        }
    }
    const auto isLandPiece = [&](size_t i) { return piece[i]->cls == harvest::LandFlat || piece[i]->cls == harvest::LandHilly; };
    // The largest family joining at one height (within 3: Lava's land pieces join at
    // 43 to 45) over one ground texture. Prefer land (a border above 16): the largest
    // such family, else the largest. A harvested world's family is its land pieces
    // whose ground is within a step of the commonest one's.
    int border = 0;
    std::vector<size_t> pool;
    std::map<int, int> heightsSeen;   // border * 32 + ground -> sections
    if (harvested) {
        border = lib->land;
        int grounds[16] = {};
        for (size_t i = 0; i < all.size(); ++i) if (isLandPiece(i)) ++grounds[std::min(15, int(piece[i]->ground))];
        const int g = int(std::max_element(grounds, grounds + 16) - grounds);
        for (size_t i = 0; i < all.size(); ++i)
            if (isLandPiece(i) && std::abs(int(piece[i]->ground) - g) <= 1) pool.push_back(i);
        if (pool.size() < 16)   // too few to lay a map's land without repeats: all of them
            for (size_t i = 0; i < all.size(); ++i)
                if (isLandPiece(i) && std::abs(int(piece[i]->ground) - g) > 1) pool.push_back(i);
    }
    for (const auto& c : all) if (c.border >= 0 && !harvested) ++heightsSeen[c.border * 32 + c.ground];
    for (bool landOnly : {true, false}) {
        if (harvested) break;
        for (const auto& [key, unused] : heightsSeen) {
            (void)unused;
            const int b = key / 32, g = key % 32;
            if (landOnly && b < 16) continue;
            std::vector<size_t> family;
            for (size_t i = 0; i < all.size(); ++i)
                if (all[i].border >= 0 && all[i].ground == g && std::abs(all[i].border - b) <= 3) family.push_back(i);
            if (family.size() > pool.size()) { pool = std::move(family); border = b; }
        }
        if (!pool.empty()) break;
    }
    if (pool.empty() && !harvested) throw std::runtime_error(std::string("no tileable TA sections for ") + W.sections);
    // A harvested world whose maps gave no land piece (Water World): no corner pattern
    // is settled to land, and no islet is four corners (its middle would be land).
    const bool noLand = harvested && pool.empty();

    Result r;
    tnt::Map& m = r.map;
    m.width = std::max(32, int(p.widthCells) & ~1);
    m.height = std::max(32, int(p.heightCells) & ~1);
    m.blocksX = m.width / 2; m.blocksY = m.height / 2;
    m.seaLevel = W.sea;
    m.heights.assign(size_t(m.width) * m.height, uint8_t(border));
    m.features.assign(size_t(m.width) * m.height, 0xFFFF);
    m.cellExtra.assign(size_t(m.width) * m.height, 0);
    m.tileIndex.assign(size_t(m.blocksX) * m.blocksY, 0);
    std::mt19937_64 rng(p.seed ^ 0x7a9e1d5cULL);

    // Filler: the corner tile of the family's first section (its corner sits at the border height).
    std::map<size_t, uint16_t> baseOf;   // section index -> first tile in m.tileGfx
    auto addSection = [&](size_t si) -> uint16_t {
        auto it = baseOf.find(si);
        if (it != baseOf.end()) return it->second;
        const uint16_t base = uint16_t(m.tileGfx.size() / 1024);
        m.tileGfx.insert(m.tileGfx.end(), all[si].tiles.begin(), all[si].tiles.end());
        baseOf[si] = base;
        return base;
    };
    // A harvested world's tiles go in by content: one copy of each, whichever donor
    // maps hold it (FNV-64 then the pixels).
    std::vector<int32_t> internOf(donorTile.size(), -1);
    std::map<uint64_t, std::vector<uint16_t>> byContent;
    const auto intern = [&](uint32_t dt) -> uint16_t {
        if (internOf[dt] >= 0) return uint16_t(internOf[dt]);
        const uint8_t* px = donorTile[dt];
        uint64_t hsh = 1469598103934665603ULL;
        for (int i = 0; i < 1024; ++i) { hsh ^= px[i]; hsh *= 1099511628211ULL; }
        auto& same = byContent[hsh];
        for (const uint16_t t : same)
            if (std::memcmp(m.tileGfx.data() + size_t(t) * 1024, px, 1024) == 0) { internOf[dt] = t; return t; }
        const uint16_t t = uint16_t(m.tileGfx.size() / 1024);
        m.tileGfx.insert(m.tileGfx.end(), px, px + 1024);
        same.push_back(t);
        internOf[dt] = t;
        return t;
    };
    // A section's block tile, in the map.
    const auto tileOf = [&](size_t si, size_t block) -> uint16_t {
        if (harvested) return intern(all[si].tileMap[block]);
        return uint16_t(addSection(si) + all[si].tileMap[block]);
    };
    // Open ground: not one tile over and over but a random mix of the family's flat
    // tiles -- blocks of its sections whose four height samples sit within 2 of the
    // border, so the ground stays level -- from up to 12 sections, no tile twice beside
    // itself. A family with none falls back to its first section's corner tile. A
    // harvested world lays a whole piece on every coarse cell instead (below).
    std::vector<uint16_t> plain;
    if (!harvested) {
        std::vector<size_t> order(pool);
        for (size_t i = order.size(); i > 1; --i) std::swap(order[i - 1], order[size_t(roll(rng, i))]);
        int sections = 0;
        for (size_t si : order) {
            if (sections >= 12) break;
            const Sct& c = all[si];
            std::vector<int> blocks;
            for (int y = 0; y < c.h; ++y)
                for (int x = 0; x < c.w; ++x) {
                    bool flat = true;
                    for (int dz = 0; dz < 2 && flat; ++dz)
                        for (int dx = 0; dx < 2 && flat; ++dx)
                            flat = std::abs(int(c.heights[size_t(y * 2 + dz) * c.w * 2 + x * 2 + dx]) - border) <= 2;
                    if (flat) blocks.push_back(y * c.w + x);
                }
            if (blocks.size() < 4) continue;
            const uint16_t base = addSection(si);
            for (int b : blocks) plain.push_back(uint16_t(base + c.tileMap[size_t(b)]));
            ++sections;
        }
        std::sort(plain.begin(), plain.end());
        plain.erase(std::unique(plain.begin(), plain.end()), plain.end());
        // Only tiles near the mix's usual brightness: a darker or lighter variant
        // stands out as a square on open ground.
        if (pal.size() >= 1024 && plain.size() > 8) {
            std::vector<std::pair<int, uint16_t>> lum;
            for (uint16_t t : plain) {
                int sum = 0;
                for (int i = 0; i < 1024; ++i) {
                    const uint8_t c = m.tileGfx[size_t(t) * 1024 + size_t(i)];
                    sum += pal[size_t(c) * 4] * 3 + pal[size_t(c) * 4 + 1] * 6 + pal[size_t(c) * 4 + 2];   // RGBA entries
                }
                lum.push_back({sum / 1024, t});
            }
            std::vector<int> v;
            for (const auto& [l, t] : lum) v.push_back(l);
            std::nth_element(v.begin(), v.begin() + long(v.size() / 2), v.end());
            const int median = v[v.size() / 2];
            std::vector<uint16_t> kept;
            for (const auto& [l, t] : lum) if (std::abs(l - median) * 100 <= median * 8) kept.push_back(t);
            if (kept.size() >= 4) plain = std::move(kept);
        }
    }
    if (plain.empty() && !harvested) plain.push_back(uint16_t(addSection(pool[0]) + all[pool[0]].tileMap[0]));
    for (int by = 0; by < m.blocksY && !harvested; ++by)
        for (int bx = 0; bx < m.blocksX; ++bx) {
            uint16_t t = plain[size_t(roll(rng, plain.size()))];
            for (int tries = 0; tries < 4 && plain.size() > 2; ++tries) {
                const bool left = bx > 0 && m.tileIndex[size_t(by) * m.blocksX + bx - 1] == t;
                const bool up = by > 0 && m.tileIndex[size_t(by - 1) * m.blocksX + bx] == t;
                if (!left && !up) break;
                t = plain[size_t(roll(rng, plain.size()))];
            }
            m.tileIndex[size_t(by) * m.blocksX + bx] = t;
        }
    // Starts: evenly round the map, inset from the edge.
    const int n = std::clamp(int(p.players), 2, kMaxPlayers);
    for (int i = 0; i < n; ++i) {
        int cx, cz;
        if (v10) {
            const double a = 2.0 * 3.14159265358979323846 * (double(i) + 0.125) / n;
            cx = int(m.width / 2 + std::cos(a) * m.width * 0.36);
            cz = int(m.height / 2 + std::sin(a) * m.height * 0.36);
        } else {   // the same circle: start i at (i + 1/8) / n of a turn, 36% of the side out
            const uint32_t a = uint32_t((uint64_t(i) * 8 + 1) * 65536 / (uint64_t(n) * 8));
            cx = m.width / 2 + int(int64_t(icos(a)) * m.width * 36 / (100 * 16384));
            cz = m.height / 2 + int(int64_t(isin(a)) * m.height * 36 / (100 * 16384));
        }
        r.starts.push_back({std::clamp(cx, 4, m.width - 5), std::clamp(cz, 4, m.height - 5)});
    }
    std::vector<uint8_t> used(size_t(m.blocksX) * m.blocksY, 0);

    // WATER: the world's coast sections, all 16 x 16 blocks, each edge all land (the
    // land border), all sea (the floor, about 0) or one shore across it -- so each is
    // four corners, land or sea, a marching-squares set. A coarse grid of 16-block
    // cells gets a corner of land or sea from a smoothed random field (the slider
    // sets how much is sea; the start cells and their neighbours stay land), and each
    // cell takes a section with its corners: an all-sea one (or a coast's sea corner
    // tile), a coast, or land for the hills below. A corner pattern the world has no
    // section for is made land. The sea is set 85% of the way up from the floor to the
    // land, about where the shipped maps hold it (Green Planet: 75 under land at 84).
    //
    // Version 11 adds: SHORELINE, a bias on the field by the corner's distance from the
    // map edge (sea inland, anywhere, or round the edge) under a rank cut that keeps
    // WATER's share; ISLANDS, islets of one or four land corners set in open sea and
    // the world's island sections (sea on every edge, land inside) laid over it; and a
    // sea edge may carry shoals -- up to 40 under the sea level, not 12 above the
    // floor -- which admits Archipelago's north-west corner pieces (without them no
    // closed island can be laid there) and Green's island sections.
    //
    // Version 12's ISLANDS makes its own room. Version 11 set islets only where the
    // field had left a 3 x 3 block of sea corners, which a small map or a low WATER
    // almost never has: at 8 x 8 sections every setting above 0 gave the same map.
    // Now an islet brings the sea round it -- its eight neighbours are made sea --
    // and the slider sets how many: from one to as many as fit of a sixth of the sea
    // corners WATER asked for (four at least), the same ones and then more as it
    // rises (they are tried in one order, sea-most places first). So ISLANDS adds
    // some sea of its own. Island sections go on any open sea, not only into the
    // all-sea sections (below).
    constexpr int S = 16;
    std::vector<size_t> byPattern[16];   // corners NW 1, NE 2, SW 4, SE 8: set = land
    std::vector<size_t> isles;           // version 11: sections with sea on every edge and land inside
    int seaFloor = 255;
    // A harvested world's sea level is its reference one, and its pieces are classed
    // already (mapgen_harvest.cpp): open sea under the shoal line, 12 under it.
    const int seaMax = harvested ? std::max(0, lib->sea - 12) : v10 ? 12 : std::max(12, border * W.seaShare / 100 - 40);
    for (size_t i = 0; i < all.size() && harvested; ++i) {
        if (piece[i]->cls == harvest::Coast || piece[i]->cls == harvest::SeaOpen) byPattern[piece[i]->pattern].push_back(i);
        else if (piece[i]->cls == harvest::SeaIsle) isles.push_back(i);
        else continue;
        for (auto h : all[i].heights) seaFloor = std::min(seaFloor, int(h));
    }
    for (size_t i = 0; i < all.size() && !harvested; ++i) {
        const Sct& c = all[i];
        if (c.w != S || c.h != S) continue;
        const int cw = c.w * 2, ch = c.h * 2;
        const auto at = [&](int x, int z) { return int(c.heights[size_t(z) * cw + x]); };
        const auto land = [&](int h) { return h >= border - 10; };
        const auto sea = [&](int h) { return h <= seaMax; };
        const int corner[4] = {at(0, 0), at(cw - 1, 0), at(0, ch - 1), at(cw - 1, ch - 1)};
        int pattern = 0;
        bool ok = true;
        for (int k = 0; k < 4; ++k) {
            if (land(corner[k])) pattern |= 1 << k;
            else if (!sea(corner[k])) ok = false;
        }
        // Each edge agrees with its corners: all land, all sea, or a shore.
        const auto edgeOk = [&](int x0, int z0, int dx, int dz, int len, int a, int b) {
            const bool la = pattern >> a & 1, lb = pattern >> b & 1;
            for (int k = 0; k < len; ++k) {
                const int h = at(x0 + dx * k, z0 + dz * k);
                if (la && lb && !land(h)) return false;
                if (!la && !lb && !sea(h)) return false;
            }
            return true;
        };
        ok = ok && edgeOk(0, 0, 1, 0, cw, 0, 1) && edgeOk(0, ch - 1, 1, 0, cw, 2, 3) &&
             edgeOk(0, 0, 0, 1, ch, 0, 2) && edgeOk(cw - 1, 0, 0, 1, ch, 1, 3);
        if (!ok || pattern == 15) continue;
        byPattern[pattern].push_back(i);
        for (auto h : c.heights) seaFloor = std::min(seaFloor, int(h));
    }
    // The sea tile when the world has no all-sea section: a coast's sea corner block.
    int seaTileSection = -1, seaTileBlock = 0;
    for (int pt = 1; pt < 15 && seaTileSection < 0; ++pt)
        for (size_t si : byPattern[pt]) {
            for (int k = 0; k < 4; ++k)
                if (!(pt >> k & 1)) {
                    seaTileSection = int(si);
                    seaTileBlock = (k >= 2 ? (S - 1) * S : 0) + (k & 1 ? S - 1 : 0);
                    break;
                }
            break;
        }
    if (!v10 && !harvested) {
        // Open sea is the sections wholly under the sea; those that rise out of it are
        // islands, ISLANDS' to lay -- with the world's island sections of other sizes
        // (up to 48 blocks a side), each edge cell sea.
        const int level = seaFloor + (border - seaFloor) * W.seaShare / 100;
        std::vector<size_t> plain;
        for (size_t si : byPattern[0])
            (*std::max_element(all[si].heights.begin(), all[si].heights.end()) > level ? isles : plain).push_back(si);
        byPattern[0] = std::move(plain);
        for (size_t i = 0; i < all.size(); ++i) {
            const Sct& c = all[i];
            if ((c.w == S && c.h == S) || c.w > 48 || c.h > 48 || c.heights.empty()) continue;
            if (*std::max_element(c.heights.begin(), c.heights.end()) <= level) continue;
            const int cw = c.w * 2, ch = c.h * 2;
            bool seaEdged = true;
            for (int x = 0; x < cw && seaEdged; ++x)
                seaEdged = c.heights[size_t(x)] <= seaMax && c.heights[size_t(ch - 1) * cw + x] <= seaMax;
            for (int z = 0; z < ch && seaEdged; ++z)
                seaEdged = c.heights[size_t(z) * cw] <= seaMax && c.heights[size_t(z) * cw + cw - 1] <= seaMax;
            if (seaEdged) isles.push_back(i);
        }
    }
    // The four straight coasts and some sea, with the coasts' land at the height the
    // land sections join at (Metal's coasts stand at 139, by its flat land at 138; a
    // family whose coasts stood far off its land would meet it in cliffs and stays
    // dry). The Moon has no coast sections: no sea. On Lava the sea is lava
    // (lavaWorld). A corner the set lacks is made land by the pass below.
    bool coasts = seaTileSection >= 0;
    // A harvested world lays what coasts it has: a pattern none of its maps gave is
    // settled to land (or, on a world with no land pieces, to sea) below.
    for (int pt : {3, 5, 10, 12}) coasts = coasts && (harvested || !byPattern[pt].empty());
    if (coasts && !harvested) {
        const Sct& c = all[byPattern[3].front()];   // north land: its NW corner
        coasts = std::abs(int(c.heights[0]) - border) <= 4;
    }
    const int gx = m.blocksX / S, gz = m.blocksY / S;
    std::vector<uint8_t> landAt(size_t(gx + 1) * (gz + 1), 1);
    std::vector<uint8_t> openSea;   // version 11: blocks of open sea (1), under an island section (2)
    std::vector<std::pair<int, int>> holeCells;   // a harvested world's island holes (below)

    // A harvested world's pieces were cut from different maps, so each coarse cell's
    // piece is chosen among up to 96 candidates (from pickAt's place in its list on)
    // by how well its edges meet the neighbours already laid: the heights along the
    // seam (a shore crossing at another place shows as a step), the brightness of the
    // edge blocks' tiles (a seam of grass against rock shows as a line) and of the
    // whole piece, never the neighbour's own piece again. The first best wins: one map from one recipe.
    std::vector<int32_t> placedAt(size_t(gx) * size_t(gz), -1);   // coarse cell -> `all` index
    // A land piece's side with nothing laid beside it yet is measured against the
    // family's usual ground (the median of its land pieces' edge blocks): a piece of
    // art the window cut through (a mesa, a building) is passed over for one whose
    // edge is open ground, as the next piece will most likely be.
    int groundLum = 0;
    if (harvested) {
        std::vector<uint8_t> lums;
        for (size_t si : pool) lums.insert(lums.end(), piece[si]->edgeLum.begin(), piece[si]->edgeLum.end());
        if (!lums.empty()) {
            std::nth_element(lums.begin(), lums.begin() + long(lums.size() / 2), lums.end());
            groundLum = lums[lums.size() / 2];
        }
    }
    const auto seamScore = [&](size_t si, int x, int z) {
        long score = 0;
        const harvest::Piece& a = *piece[si];
        const auto edge = [&](int nx, int nz, int mine, int theirs) {   // edges: N 0, S 1, W 2, E 3
            if (nx < 0 || nz < 0 || nx >= gx || nz >= gz) return;
            const int32_t other = placedAt[size_t(nz) * gx + nx];
            if (other < 0) {
                if (a.cls == harvest::LandFlat || a.cls == harvest::LandHilly)
                    for (int k = 0; k < 16; ++k) score += std::abs(int(a.edgeLum[size_t(mine * 16 + k)]) - groundLum);
                return;
            }
            const harvest::Piece& b = *piece[size_t(other)];
            if (&a == &b) score += 1000000;
            const auto h = [](const harvest::Piece& q, int e, int k) {
                const int x = e == 2 ? 0 : e == 3 ? 31 : k, z = e == 0 ? 0 : e == 1 ? 31 : k;
                return int(q.heights[size_t(z) * 32 + x]);
            };
            for (int k = 0; k < 32; ++k) score += 4L * std::abs(h(a, mine, k) - h(b, theirs, k));
            for (int k = 0; k < 16; ++k)
                score += 4L * std::abs(int(a.edgeLum[size_t(mine * 16 + k)]) - int(b.edgeLum[size_t(theirs * 16 + k)]));
            score += 16L * std::abs(int(a.meanLum) - int(b.meanLum));   // a lighter or darker patch shows as a square
        };
        edge(x, z - 1, 0, 1);
        edge(x, z + 1, 1, 0);
        edge(x - 1, z, 2, 3);
        edge(x + 1, z, 3, 2);
        return score;
    };
    const auto pickBest = [&](const std::vector<size_t>& list, int x, int z) {
        const size_t n = list.size(), start = pickAt(x, z, n);
        size_t best = list[start];
        long bestScore = LONG_MAX;
        for (size_t k = 0; k < std::min<size_t>(n, 96); ++k) {
            const size_t si = list[(start + k) % n];
            const long s = seamScore(si, x, z);
            if (s < bestScore) { bestScore = s; best = si; }
        }
        return best;
    };
    // A piece on a coarse cell.
    const auto layPiece = [&](size_t si, int x, int z) {
        const Sct& c = all[si];
        const int bx = x * S, by = z * S;
        for (int yy = 0; yy < S; ++yy)
            for (int xx = 0; xx < S; ++xx) {
                used[size_t(by + yy) * m.blocksX + bx + xx] = 1;
                m.tileIndex[size_t(by + yy) * m.blocksX + bx + xx] = tileOf(si, size_t(yy) * S + xx);
            }
        for (int zz = 0; zz < S * 2; ++zz)
            for (int xx = 0; xx < S * 2; ++xx)
                m.heights[size_t(by * 2 + zz) * m.width + bx * 2 + xx] = c.heights[size_t(zz) * S * 2 + xx];
        placedAt[size_t(z) * gx + x] = int32_t(si);
    };
    // A harvested world's land: a whole land piece on every coarse cell no coast or sea
    // took -- shipped-map art is no tileable texture, and a mix of single tiles reads
    // as noise. HILLS' share of them (0 to 85%) are hilly pieces, the rest flat; Urban's
    // CITY lays its busier pieces (more distinct tiles: blocks, roads) instead. The
    // cells round the starts are flat, so every start has building room.
    std::vector<size_t> flatLand, hillyLand;
    if (harvested) {
        for (size_t si : pool) {
            const bool hilly = p.mapType == Urban ? piece[si]->busy != 0 : piece[si]->cls == harvest::LandHilly;
            (hilly ? hillyLand : flatLand).push_back(si);
        }
        // A family without one kind lays the other.
        if (flatLand.empty()) flatLand = hillyLand;
        if (hillyLand.empty()) hillyLand = flatLand;
        // A world with no land pieces (Water World): a land cell, should one be left,
        // takes an island piece, or open sea.
        if (flatLand.empty()) flatLand = hillyLand = !isles.empty() ? isles : byPattern[0];
        if (flatLand.empty()) throw std::runtime_error(std::string("no terrain pieces in the game's ") + W.planet + " maps");
    }
    bool landLaid = false;
    const auto layLand = [&] {
        landLaid = true;
        std::mt19937_64 hrng = stream(0x48494c4c53ULL);
        const int share = 85 * hillsV / 255;
        for (int z = 0; z < gz; ++z)
            for (int x = 0; x < gx; ++x) {
                const bool hilly = int(roll(hrng, 100)) < share;
                if (used[size_t(z * S) * m.blocksX + x * S]) continue;
                bool nearStart = false;
                for (const auto& [sx, sz] : r.starts)
                    nearStart = nearStart || (sx + 20 >= x * 32 && sx - 20 < x * 32 + 32 && sz + 20 >= z * 32 && sz - 20 < z * 32 + 32);
                layPiece(pickBest(hilly && !nearStart ? hillyLand : flatLand, x, z), x, z);
            }
    };
    // The seams a harvested world's sea and shores left: the three cells either side of
    // every coarse edge move toward the two edge cells' mean (land edges are feathered
    // to one height already, so they stay as they are).
    const auto smoothSeams = [&] {
        const int w = m.width;
        const auto blend = [&](uint8_t& v, int toward, int d) { v = uint8_t(int(v) + (toward * (3 - d)) / 3); };
        for (int x = 1; x < gx; ++x) {
            const int X = x * 32;
            for (int z = 0; z < m.height; ++z) {
                uint8_t* row = m.heights.data() + size_t(z) * w;
                const int a = row[X - 1], b = row[X], avg = (a + b) / 2;
                if (a == b) continue;
                for (int d = 0; d < 3; ++d) { blend(row[X - 1 - d], avg - a, d); blend(row[X + d], avg - b, d); }
            }
        }
        for (int z = 1; z < gz; ++z) {
            const int Z = z * 32;
            for (int x = 0; x < w; ++x) {
                const int a = m.heights[size_t(Z - 1) * w + x], b = m.heights[size_t(Z) * w + x], avg = (a + b) / 2;
                if (a == b) continue;
                for (int d = 0; d < 3; ++d) {
                    blend(m.heights[size_t(Z - 1 - d) * w + x], avg - a, d);
                    blend(m.heights[size_t(Z + d) * w + x], avg - b, d);
                }
            }
        }
    };
    if (coasts && waterV && gx >= 2 && gz >= 2 && v10) {
        std::vector<double> field(landAt.size());
        for (auto& v : field) v = roll01(rng);
        for (int pass = 0; pass < 2; ++pass) {   // smoothed, so the sea runs in bodies
            std::vector<double> next(field.size());
            for (int z = 0; z <= gz; ++z)
                for (int x = 0; x <= gx; ++x) {
                    double sum = 0; int cnt = 0;
                    for (int dz = -1; dz <= 1; ++dz)
                        for (int dx = -1; dx <= 1; ++dx) {
                            const int nx = x + dx, nz = z + dz;
                            if (nx < 0 || nz < 0 || nx > gx || nz > gz) continue;
                            sum += field[size_t(nz) * (gx + 1) + nx]; ++cnt;
                        }
                    next[size_t(z) * (gx + 1) + x] = sum / cnt;
                }
            field = std::move(next);
        }
        std::vector<double> sorted = field;
        std::sort(sorted.begin(), sorted.end());
        const double share = 0.7 * p.waterDensity / 255.0;
        const double cut = sorted[std::min(sorted.size() - 1, size_t(share * double(sorted.size())))];
        for (size_t k = 0; k < field.size(); ++k) landAt[k] = share > 0 && field[k] < cut ? 0 : 1;
        // Every start's cell and its neighbours stay land.
        for (const auto& [sx, sz] : r.starts) {
            const int cx = sx / (S * 2), cz = sz / (S * 2);
            for (int z = cz - 1; z <= cz + 2; ++z)
                for (int x = cx - 1; x <= cx + 2; ++x)
                    if (x >= 0 && z >= 0 && x <= gx && z <= gz) landAt[size_t(z) * (gx + 1) + x] = 1;
        }
    } else if (coasts && waterV && gx >= 2 && gz >= 2) {
        const size_t corners = landAt.size();
        std::vector<int32_t> field(corners);
        for (auto& v : field) v = int32_t(rng() >> 48);   // 0..65535
        for (int pass = 0; pass < 2; ++pass) {   // smoothed, so the sea runs in bodies
            std::vector<int32_t> next(corners);
            for (int z = 0; z <= gz; ++z)
                for (int x = 0; x <= gx; ++x) {
                    int32_t sum = 0, cnt = 0;
                    for (int dz = -1; dz <= 1; ++dz)
                        for (int dx = -1; dx <= 1; ++dx) {
                            const int nx = x + dx, nz = z + dz;
                            if (nx < 0 || nz < 0 || nx > gx || nz > gz) continue;
                            sum += field[size_t(nz) * (gx + 1) + nx]; ++cnt;
                        }
                    next[size_t(z) * (gx + 1) + x] = sum / cnt;
                }
            field = std::move(next);
        }
        // SHORELINE: the field is lowered (sea) or raised (land) by how far the corner
        // is from the map edge -- 0 pushes the sea inland, 255 round the edge, 128
        // leaves it where it fell. At either end the push (12192) is about three times
        // the smoothed field's spread.
        const int dmax = std::max(1, std::min(gx, gz) / 2);
        for (int z = 0; z <= gz; ++z)
            for (int x = 0; x <= gx; ++x) {
                const int d = std::min(std::min(x, gx - x), std::min(z, gz - z));
                const int t = std::clamp(2 * d - dmax, -dmax, dmax);   // -dmax at the edge, +dmax in the middle
                field[size_t(z) * (gx + 1) + x] += (shoreV - 128) * t * 96 / dmax;
            }
        // WATER: the lowest share of the corners is sea, up to 70% of them.
        std::vector<int32_t> sorted = field;
        std::sort(sorted.begin(), sorted.end());
        // A harvested world's top share is its own (Water World: all of them).
        const size_t seaShare = harvested ? size_t(HW->maxSeaShare) : 70;
        const size_t seaCut = corners * size_t(waterV) * seaShare / 25500;
        const int32_t cut = sorted[std::min(corners - 1, seaCut)];
        for (size_t k = 0; k < corners; ++k) landAt[k] = field[k] < cut || (harvested && seaCut >= corners) ? 0 : 1;
        // Every start's cell and its neighbours stay land: sixteen corners round the
        // start, or -- on a map too small to give every player that and still have a
        // sea -- the nine round the start's nearest corner.
        const bool roomy = corners >= r.starts.size() * 32;
        std::vector<uint8_t> guard(corners, 0);   // the starts' corners
        // ISLANDS' guard (version 12): the same on a roomy map; on a small one only
        // the four corners of the section each start stands in, so an islet's ring of
        // sea may come up to it -- nine corners to each of four starts leave an 8 x 8
        // map room for one islet at most.
        std::vector<uint8_t> core(corners, 0);
        for (const auto& [sx, sz] : r.starts) {
            const int cx = sx / (S * 2), cz = sz / (S * 2);
            for (int z = cz; z <= cz + 1; ++z)
                for (int x = cx; x <= cx + 1; ++x)
                    if (x <= gx && z <= gz) core[size_t(z) * (gx + 1) + x] = 1;
        }
        for (const auto& [sx, sz] : r.starts) {
            const int cx = roomy ? sx / (S * 2) : (sx + S) / (S * 2) - 1, cz = roomy ? sz / (S * 2) : (sz + S) / (S * 2) - 1;
            for (int z = cz - (roomy ? 1 : 0); z <= cz + 2; ++z)
                for (int x = cx - (roomy ? 1 : 0); x <= cx + 2; ++x)
                    if (x >= 0 && z >= 0 && x <= gx && z <= gz) {
                        guard[size_t(z) * (gx + 1) + x] = 1;
                        // Water World's starts stand in its sea (its commanders are amphibious).
                        if (!harvested || !HW->startsAtSea) landAt[size_t(z) * (gx + 1) + x] = 1;
                    }
        }
        // ISLANDS: islets set in open sea, one land corner (four coast sections round
        // it) or a block of four, each with sea on every side so it is a land mass of
        // its own and makes no pattern the world lacks. A tenth of the sea's corners
        // at the top of the slider, which also makes more of them the larger kind.
        // A world with no land pieces (Water World) has its island pieces only: its
        // corner coasts are reefs the window cut.
        bool islets = islandsV > 0 && !noLand;
        for (int pt : {1, 2, 4, 8}) islets = islets && !byPattern[pt].empty();
        // A harvested world whose maps gave no corner coasts for an islet (Acid) but
        // island pieces makes its islands as holes: a coarse cell's four corners made
        // sea (a lake, where the land is), which an island piece then takes.
        const bool seaHoles = harvested && !islets && islandsV > 0 && !noLand && !isles.empty();
        if ((islets || seaHoles) && v12) {
            // Version 12. An islet is one land corner, or a block of four, with every
            // corner round it sea: the land corners there are made sea, the starts' own
            // excepted (a place whose ring would take one is passed over), and so are
            // places that would leave a corner pattern the world has no section for.
            // Up to a sixth of the sea corners WATER cut, and never fewer than four.
            const int asked = int(corners * size_t(waterV) * 70 / 25500);   // the sea corners WATER cut
            const int room = std::max(4, asked / 6);
            const std::vector<uint8_t>& keep = roomy ? guard : core;
            std::mt19937_64 irng = stream(0x151e75ULL);
            struct Site { int x, z, big, cost; };
            std::vector<Site> sites;
            for (int z = 1; z < gz; ++z)
                for (int x = 1; x < gx; ++x) sites.push_back({x, z, 0, 0});
            for (size_t i = sites.size(); i > 1; --i) std::swap(sites[i - 1], sites[size_t(roll(irng, i))]);
            for (auto& site : sites) {   // one in three is tried as the larger kind first
                site.big = roll(irng, 3) == 0;
                for (int z = site.z - 1; z <= site.z + 1; ++z)
                    for (int x = site.x - 1; x <= site.x + 1; ++x) site.cost += landAt[size_t(z) * (gx + 1) + x];
            }
            // Where the sea already is first: the places that take the least land.
            std::stable_sort(sites.begin(), sites.end(), [](const Site& a, const Site& b) { return a.cost < b.cost; });
            std::vector<uint8_t> islet(corners, 0);   // 1 an islet's land, 2 its ring of sea
            const auto fits = [&](int x0, int z0, int n) {   // an n x n block of land corners at (x0, z0)
                if (x0 < 1 || z0 < 1 || x0 + n > gx || z0 + n > gz) return false;
                for (int z = z0 - 1; z <= z0 + n; ++z)
                    for (int x = x0 - 1; x <= x0 + n; ++x) {
                        const size_t k = size_t(z) * (gx + 1) + x;
                        const bool inside = x >= x0 && x < x0 + n && z >= z0 && z < z0 + n;
                        if (keep[k] || islet[k] == 1 || (inside && islet[k])) return false;
                    }
                return true;
            };
            const auto lay = [&](int x0, int z0, int n) {
                std::vector<uint8_t> before;
                for (int z = z0 - 1; z <= z0 + n; ++z)
                    for (int x = x0 - 1; x <= x0 + n; ++x) {
                        const size_t k = size_t(z) * (gx + 1) + x;
                        before.push_back(landAt[k]);
                        landAt[k] = x >= x0 && x < x0 + n && z >= z0 && z < z0 + n;
                    }
                // Every cell that touches a changed corner keeps a pattern the world has.
                bool ok = true;
                for (int z = std::max(0, z0 - 2); z <= std::min(gz - 1, z0 + n) && ok; ++z)
                    for (int x = std::max(0, x0 - 2); x <= std::min(gx - 1, x0 + n) && ok; ++x) {
                        const int pt = landAt[size_t(z) * (gx + 1) + x] | landAt[size_t(z) * (gx + 1) + x + 1] << 1 |
                                       landAt[size_t(z + 1) * (gx + 1) + x] << 2 | landAt[size_t(z + 1) * (gx + 1) + x + 1] << 3;
                        ok = pt == 0 || (pt == 15 && !noLand) || !byPattern[pt].empty();
                    }
                size_t at = 0;
                for (int z = z0 - 1; z <= z0 + n; ++z)
                    for (int x = x0 - 1; x <= x0 + n; ++x) {
                        const size_t k = size_t(z) * (gx + 1) + x;
                        if (!ok) landAt[k] = before[at];
                        else islet[k] = landAt[k] ? 1 : 2;
                        ++at;
                    }
                return ok;
            };
            const auto layHole = [&](int x0, int z0) {   // the cell (x0, z0)'s corners made sea
                if (x0 + 1 > gx || z0 + 1 > gz) return false;
                for (int z = z0; z <= z0 + 1; ++z)
                    for (int x = x0; x <= x0 + 1; ++x)
                        if (keep[size_t(z) * (gx + 1) + x] || islet[size_t(z) * (gx + 1) + x]) return false;
                uint8_t before[4];
                for (int k = 0; k < 4; ++k) {
                    uint8_t& c = landAt[size_t(z0 + k / 2) * (gx + 1) + x0 + k % 2];
                    before[k] = c; c = 0;
                }
                bool ok = true;
                for (int z = std::max(0, z0 - 1); z <= std::min(gz - 1, z0 + 1) && ok; ++z)
                    for (int x = std::max(0, x0 - 1); x <= std::min(gx - 1, x0 + 1) && ok; ++x) {
                        const int pt = landAt[size_t(z) * (gx + 1) + x] | landAt[size_t(z) * (gx + 1) + x + 1] << 1 |
                                       landAt[size_t(z + 1) * (gx + 1) + x] << 2 | landAt[size_t(z + 1) * (gx + 1) + x + 1] << 3;
                        ok = pt == 0 || pt == 15 || !byPattern[pt].empty();
                    }
                for (int k = 0; k < 4; ++k) {
                    const size_t c = size_t(z0 + k / 2) * (gx + 1) + x0 + k % 2;
                    if (!ok) landAt[c] = before[k];
                    else islet[c] = 2;
                }
                if (ok) holeCells.push_back({x0, z0});
                return ok;
            };
            const auto layUpTo = [&](int count) {
                int made = 0;
                for (const Site& site : sites) {
                    if (made >= count) break;
                    if (seaHoles) { made += layHole(site.x, site.z); continue; }
                    if (site.big && fits(site.x, site.z, 2) && lay(site.x, site.z, 2)) { ++made; continue; }
                    if (fits(site.x, site.z, 1) && lay(site.x, site.z, 1)) ++made;
                }
                return made;
            };
            // How many the map has room for (a small map, or one with many starts,
            // holds fewer than WATER would pay for): the slider runs from one to that.
            const std::vector<uint8_t> landBefore = landAt;
            const int holds = layUpTo(room);
            landAt = landBefore;
            std::fill(islet.begin(), islet.end(), uint8_t(0));
            holeCells.clear();
            layUpTo(std::max(1, (holds * islandsV + 127) / 255));
        } else if (islets) {
            size_t seaCorners = 0;
            for (uint8_t v : landAt) seaCorners += !v;
            const int want = seaCorners ? std::max(1, int(seaCorners * size_t(islandsV) / 2550)) : 0;
            for (int made = 0, tries = 0; made < want && tries < want * 20; ++tries) {
                const int big = int(roll(rng, 255)) < islandsV / 2 ? 1 : 0;
                if (gx - 1 - big < 1 || gz - 1 - big < 1) continue;
                const int x0 = rollIn(rng, 1, gx - 1 - big), z0 = rollIn(rng, 1, gz - 1 - big);
                bool open = true;
                for (int z = z0 - 1; z <= z0 + big + 1 && open; ++z)
                    for (int x = x0 - 1; x <= x0 + big + 1 && open; ++x) open = !landAt[size_t(z) * (gx + 1) + x];
                if (!open) continue;
                for (int z = z0; z <= z0 + big; ++z)
                    for (int x = x0; x <= x0 + big; ++x) landAt[size_t(z) * (gx + 1) + x] = 1;
                ++made;
            }
        }
        openSea.assign(used.size(), 0);
    }
    if (coasts && waterV && gx >= 2 && gz >= 2) {
        // A pattern with no section (a diagonal, say) is made land, until none is left.
        const auto settle = [&] {
            for (bool changed = true; changed;) {
                changed = false;
                for (int z = 0; z < gz; ++z)
                    for (int x = 0; x < gx; ++x) {
                        uint8_t* c[4] = {&landAt[size_t(z) * (gx + 1) + x], &landAt[size_t(z) * (gx + 1) + x + 1],
                                         &landAt[size_t(z + 1) * (gx + 1) + x], &landAt[size_t(z + 1) * (gx + 1) + x + 1]};
                        const int pt = *c[0] | *c[1] << 1 | *c[2] << 2 | *c[3] << 3;
                        if (pt == 15 || pt == 0 || !byPattern[pt].empty()) continue;
                        for (auto* v : c) *v = noLand ? 0 : 1;
                        changed = true;
                    }
            }
        };
        settle();
        // Lava (version 12): its sea is blocked (lavaWorld), so the starts are joined
        // by land. Two land corners side by side have a section edge of land between
        // them, with a section on either side of it unless the edge is the map's own
        // (which the map boundary takes): over those links every start's corner is
        // brought into the first start's land mass by the path that lands the fewest
        // sea corners. The finished map is checked cell by cell below (`joined`).
        const auto joinStarts = [&] {
            const int cw = gx + 1;
            const auto cornerOf = [&](const std::pair<int, int>& start) {
                return std::clamp((start.second + S) / (S * 2), 0, gz) * cw + std::clamp((start.first + S) / (S * 2), 0, gx);
            };
            const auto linked = [&](int a, int b) {   // side by side, not both on one edge of the map
                const int ax = a % cw, az = a / cw, bz = b / cw;
                if (az == bz) return az != 0 && az != gz;
                return ax != 0 && ax != gx;
            };
            bool changed = false;
            for (size_t i = 1; i < r.starts.size(); ++i) {
                // Cheapest path from the first start's corner: 0 onto land, 1 onto sea.
                const int from = cornerOf(r.starts[0]), to = cornerOf(r.starts[i]);
                std::vector<int> cost(landAt.size(), 1 << 30), parent(landAt.size(), -1);
                std::vector<int> queue{from};   // a two-ended queue in a vector: land steps go in front
                cost[size_t(from)] = 0;
                for (size_t head = 0; head < queue.size(); ++head) {
                    const int at = queue[head];
                    const int ax = at % cw, az = at / cw;
                    const int next[4] = {ax > 0 ? at - 1 : -1, ax < gx ? at + 1 : -1, az > 0 ? at - cw : -1, az < gz ? at + cw : -1};
                    for (const int nb : next) {
                        if (nb < 0 || !linked(at, nb)) continue;
                        const int step = cost[size_t(at)] + (landAt[size_t(nb)] ? 0 : 1);
                        if (step >= cost[size_t(nb)]) continue;
                        cost[size_t(nb)] = step; parent[size_t(nb)] = at;
                        if (landAt[size_t(nb)]) queue.insert(queue.begin() + long(head) + 1, nb);
                        else queue.push_back(nb);
                    }
                }
                for (int at = to; at >= 0 && at != from; at = parent[size_t(at)])
                    if (!landAt[size_t(at)]) { landAt[size_t(at)] = 1; changed = true; }
            }
            return changed;
        };
        if (v12 && lavaWorld(p.mapType))
            while (joinStarts()) settle();
        bool any = false;
        for (int z = 0; z < gz; ++z)
            for (int x = 0; x < gx; ++x) {
                const int pt = landAt[size_t(z) * (gx + 1) + x] | landAt[size_t(z) * (gx + 1) + x + 1] << 1 |
                               landAt[size_t(z + 1) * (gx + 1) + x] << 2 | landAt[size_t(z + 1) * (gx + 1) + x + 1] << 3;
                if (pt == 15) continue;
                any = true;
                const int bx = x * S, by = z * S;
                if (pt == 0 && !openSea.empty())
                    for (int yy = 0; yy < S; ++yy)
                        for (int xx = 0; xx < S; ++xx) openSea[size_t(by + yy) * m.blocksX + bx + xx] = 1;
                if (pt == 0 && byPattern[0].empty()) {   // open sea from a coast's sea tile
                    const uint16_t tile = tileOf(size_t(seaTileSection), size_t(seaTileBlock));
                    for (int yy = 0; yy < S; ++yy)
                        for (int xx = 0; xx < S; ++xx) {
                            used[size_t(by + yy) * m.blocksX + bx + xx] = 1;
                            m.tileIndex[size_t(by + yy) * m.blocksX + bx + xx] = tile;
                        }
                    for (int zz = 0; zz < S * 2; ++zz)
                        for (int xx = 0; xx < S * 2; ++xx)
                            m.heights[size_t(by * 2 + zz) * m.width + bx * 2 + xx] = uint8_t(seaFloor);
                    continue;
                }
                const auto& list = byPattern[pt];
                if (harvested) { layPiece(pickBest(list, x, z), x, z); continue; }
                const size_t si = list[v12 ? pickAt(x, z, list.size()) : size_t(roll(rng, list.size()))];
                const Sct& c = all[si];
                const uint16_t base = addSection(si);
                for (int yy = 0; yy < S; ++yy)
                    for (int xx = 0; xx < S; ++xx) {
                        used[size_t(by + yy) * m.blocksX + bx + xx] = 1;
                        m.tileIndex[size_t(by + yy) * m.blocksX + bx + xx] = uint16_t(base + c.tileMap[size_t(yy) * S + xx]);
                    }
                for (int zz = 0; zz < S * 2; ++zz)
                    for (int xx = 0; xx < S * 2; ++xx)
                        m.heights[size_t(by * 2 + zz) * m.width + bx * 2 + xx] = c.heights[size_t(zz) * S * 2 + xx];
            }
        if (any) m.seaLevel = uint8_t(harvested ? lib->sea : seaFloor + (border - seaFloor) * W.seaShare / 100);
        // A harvested world: its land, then the seams smoothed, before any island goes down.
        // ISLANDS: the world's island sections over the open sea, anywhere they fit
        // clear of each other, until they cover the slider's share of it (to a half).
        if (harvested) {
            // A harvested world's land, then its island pieces: each a whole coarse
            // cell of open sea (its edges are sea), in one shuffled order, until they
            // take the slider's share of those cells (to a half); then the seams.
            layLand();
            if (islandsV > 0 && !isles.empty()) {
                std::mt19937_64 srng = stream(0x15ec7105ULL);
                std::vector<std::pair<int, int>> order;
                for (int z = 0; z < gz; ++z)
                    for (int x = 0; x < gx; ++x) order.push_back({x, z});
                for (size_t i = order.size(); i > 1; --i) std::swap(order[i - 1], order[size_t(roll(srng, i))]);
                const auto seaCell = [&](int x, int z) {
                    return !landAt[size_t(z) * (gx + 1) + x] && !landAt[size_t(z) * (gx + 1) + x + 1] &&
                           !landAt[size_t(z + 1) * (gx + 1) + x] && !landAt[size_t(z + 1) * (gx + 1) + x + 1];
                };
                // The island holes first: each one's island.
                std::vector<uint8_t> holed(size_t(gx) * gz, 0);
                for (const auto& [x, z] : holeCells)
                    if (seaCell(x, z)) { layPiece(pickBest(isles, x, z), x, z); holed[size_t(z) * gx + x] = 1; }
                size_t seaCells = 0;
                for (const auto& [x, z] : order) seaCells += seaCell(x, z) && !holed[size_t(z) * gx + x];
                const size_t want = seaCells * size_t(islandsV) * 50 / 25500;
                size_t covered = 0;
                for (const auto& [x, z] : order) {
                    if (holed[size_t(z) * gx + x]) continue;
                    if (covered >= want) break;
                    if (!seaCell(x, z)) continue;
                    layPiece(pickBest(isles, x, z), x, z);
                    ++covered;
                }
            }
            if (any) smoothSeams();
        } else if (v12 && islandsV > 0 && !isles.empty() && !openSea.empty()) {
            // Version 12: open sea is every block wholly under the shoal line (seaMax),
            // in an all-sea section or on the sea side of a coast, and an island section
            // goes where its blocks and the ring of blocks round it are all open, so it
            // touches no land -- not only into the all-sea sections, which a small map
            // hardly has. Every coarse cell in one shuffled order, twice round, each with
            // its section and place drawn whether it is laid or not, so a higher setting
            // lays the same islands and then more: up to half the open sea's blocks.
            const int bw = m.blocksX, bh = m.blocksY;
            size_t open = 0;
            for (int by = 0; by < bh; ++by)
                for (int bx = 0; bx < bw; ++bx) {
                    bool sea = true;
                    for (int z = 0; z < 2 && sea; ++z)
                        for (int x = 0; x < 2 && sea; ++x) sea = m.heights[size_t(by * 2 + z) * m.width + bx * 2 + x] <= seaMax;
                    openSea[size_t(by) * bw + bx] = sea;
                    open += sea;
                }
            std::mt19937_64 srng = stream(0x15ec7105ULL);
            std::vector<std::pair<int, int>> order;
            for (int z = 0; z < gz; ++z)
                for (int x = 0; x < gx; ++x) order.push_back({x, z});
            for (size_t i = order.size(); i > 1; --i) std::swap(order[i - 1], order[size_t(roll(srng, i))]);
            const size_t want = open * size_t(islandsV) * 50 / 25500;
            size_t covered = 0;
            for (int round = 0; round < 2; ++round)
                for (const auto& [cx, cz] : order) {
                    const size_t si = isles[size_t(roll(srng, isles.size()))];
                    const Sct& c = all[si];
                    const int bx = cx * S + rollIn(srng, 0, S - 1) - c.w / 2, by = cz * S + rollIn(srng, 0, S - 1) - c.h / 2;
                    if (covered >= want || bx < 0 || by < 0 || bx + c.w > bw || by + c.h > bh) continue;
                    bool fits = true;
                    for (int y = std::max(0, by - 1); y < std::min(bh, by + c.h + 1) && fits; ++y)
                        for (int x = std::max(0, bx - 1); x < std::min(bw, bx + c.w + 1) && fits; ++x)
                            fits = openSea[size_t(y) * bw + x] == 1;
                    if (!fits) continue;
                    const uint16_t base = addSection(si);
                    for (int y = 0; y < c.h; ++y)
                        for (int x = 0; x < c.w; ++x) {
                            openSea[size_t(by + y) * bw + bx + x] = 2;
                            m.tileIndex[size_t(by + y) * bw + bx + x] = uint16_t(base + c.tileMap[size_t(y) * c.w + x]);
                        }
                    for (int z = 0; z < c.h * 2; ++z)
                        for (int x = 0; x < c.w * 2; ++x)
                            m.heights[size_t(by * 2 + z) * m.width + bx * 2 + x] = c.heights[size_t(z) * c.w * 2 + x];
                    covered += size_t(c.w) * size_t(c.h);
                }
        } else if (islandsV > 0 && !isles.empty() && !openSea.empty()) {
            std::vector<std::pair<int, int>> cells;   // the open-sea cells of the coarse grid
            for (int z = 0; z < gz; ++z)
                for (int x = 0; x < gx; ++x)
                    if (openSea[size_t(z * S) * m.blocksX + x * S]) cells.push_back({x, z});
            const size_t want = cells.size() * S * S * size_t(islandsV) * 50 / 25500;
            size_t covered = 0;
            for (size_t attempt = 0; covered < want && attempt < cells.size() * 8; ++attempt) {
                const auto [cx, cz] = cells[size_t(roll(rng, cells.size()))];
                const size_t si = isles[size_t(roll(rng, isles.size()))];
                const Sct& c = all[si];
                // A small one anywhere in its cell; a larger one from the cell's corner.
                const int bx = cx * S + rollIn(rng, 0, std::max(0, S - c.w)), by = cz * S + rollIn(rng, 0, std::max(0, S - c.h));
                if (bx + c.w > m.blocksX || by + c.h > m.blocksY) continue;
                bool open = true;
                for (int y = 0; y < c.h && open; ++y)
                    for (int x = 0; x < c.w && open; ++x) open = openSea[size_t(by + y) * m.blocksX + bx + x] == 1;
                if (!open) continue;
                const uint16_t base = addSection(si);
                for (int y = 0; y < c.h; ++y)
                    for (int x = 0; x < c.w; ++x) {
                        openSea[size_t(by + y) * m.blocksX + bx + x] = 2;
                        m.tileIndex[size_t(by + y) * m.blocksX + bx + x] = uint16_t(base + c.tileMap[size_t(y) * c.w + x]);
                    }
                for (int z = 0; z < c.h * 2; ++z)
                    for (int x = 0; x < c.w * 2; ++x)
                        m.heights[size_t(by * 2 + z) * m.width + bx * 2 + x] = c.heights[size_t(z) * c.w * 2 + x];
                covered += size_t(c.w) * size_t(c.h);
            }
        }
    }
    // A harvested map without a sea: its land is every coarse cell (layLand), which
    // leaves the section worlds' HILLS below nothing to cover.
    if (harvested && !landLaid) layLand();
    // HILLS: the family's sections with real relief (more than 10 between their
    // lowest and highest point) -- its flat ones only add more of what the open
    // ground already is. Metal's land family is one flat section, so it has no HILLS
    // slider (version 11 lays it at the middle setting, as its maps always looked).
    std::vector<size_t> hilly;
    for (size_t si : pool) {
        const auto [lo, hi] = std::minmax_element(all[si].heights.begin(), all[si].heights.end());
        if (lo != all[si].heights.end() && int(*hi) - int(*lo) > 10) hilly.push_back(si);
    }
    const std::vector<size_t>& hills = hilly.empty() ? pool : hilly;
    // Sections go down at random spots until they cover the slider's share of the
    // land (0 to 85%), so the middle of the slider is half as hilly as its top
    // (a per-block chance saturates: one section covers many blocks).
    if (v12) rng = stream(0x48494c4c53ULL);
    size_t landBlocks = 0, covered = 0;
    for (uint8_t v : used) landBlocks += !v;
    const size_t want = v10 ? size_t(double(landBlocks) * 0.85 * (p.reliefDensity / 255.0))
                            : landBlocks * 85 * size_t(hillsV) / 25500;
    for (int attempt = 0; covered < want && attempt < m.blocksX * m.blocksY * 4; ++attempt) {
        {
            const int bx = int(roll(rng, uint64_t(m.blocksX))), by = int(roll(rng, uint64_t(m.blocksY)));
            if (used[size_t(by) * m.blocksX + bx]) continue;
            const size_t si = hills[size_t(roll(rng, hills.size()))];
            const Sct& s = all[si];
            if (bx + s.w > m.blocksX || by + s.h > m.blocksY) continue;
            bool free = true;
            for (int y = 0; y < s.h && free; ++y)
                for (int x = 0; x < s.w && free; ++x) free = !used[size_t(by + y) * m.blocksX + bx + x];
            if (!free) continue;
            const uint16_t base = addSection(si);
            for (int y = 0; y < s.h; ++y)
                for (int x = 0; x < s.w; ++x) {
                    used[size_t(by + y) * m.blocksX + bx + x] = 1;
                    m.tileIndex[size_t(by + y) * m.blocksX + bx + x] = uint16_t(base + s.tileMap[size_t(y) * s.w + x]);
                }
            for (int z = 0; z < s.h * 2; ++z)
                for (int x = 0; x < s.w * 2; ++x)
                    m.heights[size_t(by * 2 + z) * m.width + bx * 2 + x] = s.heights[size_t(z) * s.w * 2 + x];
            covered += size_t(s.w) * size_t(s.h);
        }
    }
    m.tileCount = int(m.tileGfx.size() / 1024);

    // The world's features: TREES (category trees), ROCKS (category rocks, reclaimable
    // metal) and metal deposits (metal > 0 and indestructible -- the patches a
    // TotalA.exe map writes its metal from, 0x4220ab). Shipped maps lay their land
    // deposits with the world's metal patches and their sea-floor ones with its aqua
    // ore (the blue crystals), never its glyphs; Metal's own patches are none (its
    // metal is surface metal), so it gets its reclaimable metal features.
    //
    // A harvested world reads its categories (harvest::WorldRules): Acid's gas plants,
    // Desert's ruins and Water World's anemones, corals and kelp for TREES (Urban's
    // trees are Green's, as on its shipped map), Crystal's spires and Ice's chunks
    // (no metal) for ROCKS, Urban's cars and trucks for METAL in version 13 and Green's
    // ore patches from version 14 (its extra folder's, as its trees); and its geothermal
    // vents (TDF geothermal, the 'G' cell a geothermal plant needs: kNetVersion 407).
    std::vector<Feat> trees, rocks, patches, aqua, salvage, vents;
    for (int folder = 0; harvested && folder < 2; ++folder) {
        const char* name = folder == 0 ? HW->folder : HW->extraFolder;
        if (!name) continue;
        for (const auto& path : vfs.list(std::string("features/") + name)) {
            if (ta::vpath::extension(path) != ".tdf") continue;
            try {
                auto b = vfs.read(path);
                auto root = tdf::parseText(std::string(b.begin(), b.end()), path);
                for (const auto& fname : root.childOrder) {
                    const tdf::Node* f = root.child(fname);
                    if (!f) continue;
                    std::string cat = f->valueOr("category", ""), low = fname;
                    for (char& c : cat) c = char(std::tolower(static_cast<unsigned char>(c)));
                    for (char& c : low) c = char(std::tolower(static_cast<unsigned char>(c)));
                    const Feat ft{fname, std::clamp(f->intOr("footprintx", 1), 1, 8),
                                  std::clamp(f->intOr("footprintz", 1), 1, 8), f->numberOr("blocking", 0) != 0};
                    const bool metal = f->numberOr("metal", 0) > 0, hard = f->numberOr("indestructible", 0) != 0;
                    const bool reclaim = f->numberOr("reclaimable", 0) != 0;
                    if (folder == 1) {   // the extra folder: its trees, and from version 14 its land ore
                        if (!metal && inList(HW->treeCats, cat)) trees.push_back(ft);
                        else if (p.formatVer >= 14 && metal && hard && low.find("glyph") == std::string::npos &&
                                 low.find("aquaore") == std::string::npos)
                            patches.push_back(ft);
                        continue;
                    }
                    if (f->numberOr("geothermal", 0) != 0) vents.push_back(ft);
                    else if (metal && hard && low.find("glyph") == std::string::npos)
                        (low.find("aquaore") != std::string::npos ? aqua : patches).push_back(ft);
                    else if (HW->treeCats && !HW->extraFolder && !metal && inList(HW->treeCats, cat))
                        trees.push_back(ft);
                    else if (inList(HW->rockCats, cat) && (HW->rockMetal ? metal && reclaim : !metal))
                        rocks.push_back(ft);
                    else if (metal && reclaim && (!HW->salvageCats || inList(HW->salvageCats, cat)))
                        salvage.push_back(ft);
                }
            } catch (...) {}
        }
    }
    for (const auto& path : vfs.list(std::string("features/") + W.features)) {
        if (harvested) break;
        if (ta::vpath::extension(path) != ".tdf") continue;
        try {
            auto b = vfs.read(path);
            auto root = tdf::parseText(std::string(b.begin(), b.end()), path);
            for (const auto& name : root.childOrder) {
                const tdf::Node* f = root.child(name);
                if (!f) continue;
                std::string cat = f->valueOr("category", ""), low = name;
                for (char& c : cat) c = char(std::tolower(static_cast<unsigned char>(c)));
                for (char& c : low) c = char(std::tolower(static_cast<unsigned char>(c)));
                const Feat ft{name, std::clamp(f->intOr("footprintx", 1), 1, 8),
                              std::clamp(f->intOr("footprintz", 1), 1, 8), f->numberOr("blocking", 0) != 0};
                const bool metal = f->numberOr("metal", 0) > 0, hard = f->numberOr("indestructible", 0) != 0;
                if (metal && hard && low.find("glyph") == std::string::npos)
                    (low.find("aquaore") != std::string::npos ? aqua : patches).push_back(ft);
                else if (metal && !hard && f->numberOr("reclaimable", 0) != 0 && cat.find("rock") != std::string::npos)
                    rocks.push_back(ft);
                else if (!metal && !hard && cat.find("tree") != std::string::npos)
                    trees.push_back(ft);
                else if (metal && f->numberOr("reclaimable", 0) != 0) salvage.push_back(ft);
            }
        } catch (...) {}
    }
    if (patches.empty() && aqua.empty()) patches = salvage;   // Metal

    // One feature to a cell, footprints apart, never in the sea; trees and rocks also
    // keep clear of the starts.
    std::vector<uint8_t> taken(size_t(m.width) * m.height, 0);
    std::vector<uint8_t> wall;   // version 12 Lava: the cells under a blocking feature (for `joined`)
    // A harvested map with no sea is checked the same way (its hills and features
    // were cut from maps nobody drew for this one).
    bool seaCells = false;
    for (size_t i = 0; i < m.heights.size() && m.seaLevel > 0 && !seaCells; ++i) seaCells = m.heights[i] <= m.seaLevel;
    const bool route = (v12 && lavaWorld(p.mapType) && m.seaLevel > 0) || (harvested && !seaCells);
    if (route) wall.assign(taken.size(), 0);
    for (const auto& [sx, sz] : r.starts)
        for (int z = sz - 6; z <= sz + 6; ++z)
            for (int x = sx - 6; x <= sx + 6; ++x)
                if (x >= 0 && z >= 0 && x < m.width && z < m.height) taken[size_t(z) * m.width + x] = 2;   // start ground
    // A deposit must take an extractor: its 3 x 3 footprint centred on the deposit,
    // with the one-cell border retail grades round a site (0x508cd0), within the
    // extractor's MaxSlope (high - low, 0x508bc1): on land all above the sea and
    // within 10 (armmex, cormex: MaxSlope 10, MaxWaterDepth 0); on the sea floor
    // at least 19 under it and within 20 (armuwmex MinWaterDepth 19, MaxSlope 24;
    // coruwmex 10, 20).
    auto buildable = [&](const Feat& f, int cx, int cz, bool sea) {
        const int mx = cx + f.fx / 2, mz = cz + f.fz / 2;
        if (mx < 3 || mz < 3 || mx + 3 >= m.width || mz + 3 >= m.height) return false;
        int lo = 255, hi = 0;
        for (int z = mz - 2; z <= mz + 2; ++z)
            for (int x = mx - 2; x <= mx + 2; ++x) {
                const int h = m.heights[size_t(z) * m.width + x];
                lo = std::min(lo, h); hi = std::max(hi, h);
                if (taken[size_t(z) * m.width + x] == 1) return false;   // a tree or a rock in the way
            }
        return sea ? hi + 19 <= int(m.seaLevel) && hi - lo <= 20 : lo > int(m.seaLevel) && hi - lo <= 10;
    };
    auto place = [&](const Feat& f, int cx, int cz, bool atStart, bool sea = false) {
        if (cx < 2 || cz < 2 || cx + f.fx + 2 >= m.width || cz + f.fz + 2 >= m.height) return false;
        for (int z = cz; z < cz + f.fz; ++z)
            for (int x = cx; x < cx + f.fx; ++x) {
                const uint8_t t = taken[size_t(z) * m.width + x];
                if (t == 1 || (t == 2 && !atStart)) return false;
                if (!sea && m.heights[size_t(z) * m.width + x] <= m.seaLevel) return false;
            }
        for (int z = cz; z < cz + f.fz; ++z)
            for (int x = cx; x < cx + f.fx; ++x) {
                taken[size_t(z) * m.width + x] = 1;
                if (f.blocks && !wall.empty()) wall[size_t(z) * m.width + x] = 1;
            }
        auto it = std::find(m.featureNames.begin(), m.featureNames.end(), f.name);
        uint16_t idx;
        if (it == m.featureNames.end()) { idx = uint16_t(m.featureNames.size()); m.featureNames.push_back(f.name); }
        else idx = uint16_t(it - m.featureNames.begin());
        m.features[size_t(cz) * m.width + cx] = idx;
        return true;
    };
    const double area = double(m.width) * m.height;       // version 10's counts
    const int64_t cells = int64_t(m.width) * m.height;    // version 11's
    // METAL: a cluster by every start, and clusters over the land and the sea floor,
    // each a few deposits apart: patches on land, aqua ore under the sea.
    if (v12) rng = stream(0x4d4554414cULL);
    if (!patches.empty() || !aqua.empty()) {
        auto deposit = [&](bool sea) -> const Feat& {
            if (sea || patches.empty()) return aqua[size_t(roll(rng, aqua.size()))];
            return patches[size_t(roll(rng, patches.size()))];
        };
        // Deposits keep 6 cells between their corners, so each takes an extractor of
        // its own with room round it, as on the shipped maps.
        std::vector<std::pair<int, int>> deposits;
        auto spaced = [&](int x, int z) {
            for (const auto& [dx, dz] : deposits)
                if (std::abs(dx - x) < 6 && std::abs(dz - z) < 6) return false;
            return true;
        };
        auto cluster = [&](int cx, int cz, int count, bool atStart, bool sea) {
            if (sea && aqua.empty()) return;
            for (int k = 0, tries = 0; k < count && tries < count * 30; ++tries) {
                const Feat& f = deposit(sea);
                const int x = cx + rollIn(rng, -7, 7), z = cz + rollIn(rng, -7, 7);
                if (!spaced(x, z) || !buildable(f, x, z, sea) || !place(f, x, z, atStart, sea)) continue;
                deposits.push_back({x, z});
                // The extractor's ground (and its border) stays clear of trees and rocks.
                const int mx = x + f.fx / 2, mz = z + f.fz / 2;
                for (int zz = mz - 2; zz <= mz + 2; ++zz)
                    for (int xx = mx - 2; xx <= mx + 2; ++xx) taken[size_t(zz) * m.width + xx] = 1;
                ++k;
            }
        };
        const int perStart = 2 + metalV * 4 / 255;   // 2..6
        for (const auto& [sx, sz] : r.starts) {
            if (v10) {
                const double a = roll01(rng) * 6.283185307179586;
                cluster(sx + int(std::cos(a) * 9), sz + int(std::sin(a) * 9), perStart, true, false);
            } else {   // 9 cells out, any way round
                const uint32_t a = uint32_t(rng() >> 48);
                const int cx = sx + icos(a) * 9 / 16384, cz = sz + isin(a) * 9 / 16384;
                // A harvested world's start in the sea (Water World's) gets aqua ore.
                const bool sea = harvested && HW->seaOre && m.seaLevel > 0 && cx >= 0 && cz >= 0 && cx < m.width &&
                                 cz < m.height && m.heights[size_t(cz) * m.width + cx] <= m.seaLevel;
                cluster(cx, cz, perStart, true, sea);
            }
        }
        // Each site lands on the land or the sea floor as it falls (a lava sea has
        // no ore: nothing is built in it; nor has Acid's).
        const bool seaOre = !aqua.empty() && m.seaLevel > 0 && !lavaWorld(p.mapType) && (!harvested || HW->seaOre);
        // A site to every 8192 cells, times 0.5 (the slider's bottom) to 3.
        const int sites = v10 ? int(area / 8192.0 * (0.5 + 2.5 * p.metalDensity / 255.0))
                              : int(cells * (255 + 5 * metalV) / (8192 * 510));
        for (int k = 0; k < sites; ++k) {
            const int cx = rollIn(rng, 6, m.width - 10), cz = rollIn(rng, 6, m.height - 10);
            const bool sea = m.heights[size_t(cz) * m.width + cx] <= m.seaLevel;
            if (sea && !seaOre) continue;
            cluster(cx, cz, rollIn(rng, 1, 3), false, sea);
        }
    }
    // A harvested world's vents: one 12 to 24 cells out from every start and one to
    // every 65536 cells, 12 cells apart at least, each where a geothermal plant could
    // stand on it (its 7 x 7 ground above the sea and within 10, clear of features).
    if (harvested && !vents.empty()) {
        std::mt19937_64 vrng = stream(0x56454e5453ULL);
        std::vector<std::pair<int, int>> placed;
        const auto ventOk = [&](const Feat& f, int x, int z) {
            const int mx = x + f.fx / 2, mz = z + f.fz / 2;
            if (mx < 5 || mz < 5 || mx + 5 >= m.width || mz + 5 >= m.height) return false;
            for (const auto& [px, pz] : placed)
                if (std::abs(px - x) < 12 && std::abs(pz - z) < 12) return false;
            int lo = 255, hi = 0;
            for (int zz = mz - 3; zz <= mz + 3; ++zz)
                for (int xx = mx - 3; xx <= mx + 3; ++xx) {
                    const int h = m.heights[size_t(zz) * m.width + xx];
                    lo = std::min(lo, h); hi = std::max(hi, h);
                    if (taken[size_t(zz) * m.width + xx] == 1) return false;
                }
            return lo > int(m.seaLevel) && hi - lo <= 10;
        };
        const auto vent = [&](int x, int z) {
            const Feat& f = vents[size_t(roll(vrng, vents.size()))];
            if (!ventOk(f, x, z) || !place(f, x, z, false)) return false;
            placed.push_back({x, z});
            const int mx = x + f.fx / 2, mz = z + f.fz / 2;   // the plant's ground stays clear
            for (int zz = mz - 3; zz <= mz + 3; ++zz)
                for (int xx = mx - 3; xx <= mx + 3; ++xx) taken[size_t(zz) * m.width + xx] = 1;
            return true;
        };
        for (const auto& [sx, sz] : r.starts)
            for (int tries = 0; tries < 40; ++tries) {
                const uint32_t a = uint32_t(vrng() >> 48);
                const int d = rollIn(vrng, 12, 24);
                if (vent(sx + icos(a) * d / 16384, sz + isin(a) * d / 16384)) break;
            }
        const int extra = int(cells / 65536);
        for (int k = 0; k < extra; ++k)
            for (int tries = 0; tries < 20; ++tries)
                if (vent(rollIn(vrng, 8, m.width - 12), rollIn(vrng, 8, m.height - 12))) break;
    }
    // TREES: woods, each a clump round a centre. Water World's grow on its sea floor.
    if (v12) rng = stream(0x5452454553ULL);
    const auto underSea = [&](const Feat& f, int cx, int cz) {
        if (cx < 0 || cz < 0 || cx + f.fx > m.width || cz + f.fz > m.height) return false;
        for (int z = cz; z < cz + f.fz; ++z)
            for (int x = cx; x < cx + f.fx; ++x)
                if (m.heights[size_t(z) * m.width + x] + 4 > int(m.seaLevel)) return false;
        return true;
    };
    if (!trees.empty() && treesV) {
        const int woods = v10 ? int(area / 2048.0 * p.treeDensity / 255.0) : int(cells * treesV / (2048 * 255));
        for (int k = 0; k < woods; ++k) {
            const int cx = rollIn(rng, 4, m.width - 6), cz = rollIn(rng, 4, m.height - 6);
            const int n = rollIn(rng, 6, 24), radius = rollIn(rng, 3, 8);
            for (int j = 0; j < n; ++j) {
                // Three draws, in a stated order. Version 10 made them as arguments of
                // one call, which its builds (GCC) evaluated last to first.
                size_t tree; int dx, dz;
                if (v10) { dz = rollIn(rng, -radius, radius); dx = rollIn(rng, -radius, radius); tree = size_t(roll(rng, trees.size())); }
                else { tree = size_t(roll(rng, trees.size())); dx = rollIn(rng, -radius, radius); dz = rollIn(rng, -radius, radius); }
                if (harvested && HW->treesInSea) {
                    if (underSea(trees[tree], cx + dx, cz + dz)) place(trees[tree], cx + dx, cz + dz, false, true);
                    continue;
                }
                place(trees[tree], cx + dx, cz + dz, false);
            }
        }
    }
    // ROCKS: scattered one by one. Crystal's spires (up to 8 x 8) and Ice's chunks
    // (4 x 4 and more) are fewer: one to 4096 and to 2048 cells at the top.
    if (v12) rng = stream(0x524f434b53ULL);
    if (!rocks.empty() && rocksV) {
        const int64_t per = p.mapType == Crystal ? 4096 : p.mapType == Ice ? 2048 : 1024;
        const int count = v10 ? int(area / 1024.0 * p.rockDensity / 255.0) : int(cells * rocksV / (per * 255));
        for (int k = 0; k < count; ++k) {
            size_t rock; int x, z;   // as the trees: version 10's order is its builds'
            if (v10) { z = rollIn(rng, 4, m.height - 8); x = rollIn(rng, 4, m.width - 8); rock = size_t(roll(rng, rocks.size())); }
            else { rock = size_t(roll(rng, rocks.size())); x = rollIn(rng, 4, m.width - 8); z = rollIn(rng, 4, m.height - 8); }
            place(rocks[rock], x, z, false);
        }
    }
    // Lava (version 12): does every start reach the first over the ground? As
    // TotalA.exe grades a cell for a vehicle (TANKSH3: a 3 x 3 footprint, MaxSlope 15,
    // docs/retail-pathfinding.md 1.3) on a lava world: a cell is closed when its
    // lowest corner is at or under the sea level (the lava block, 1.7), when its four
    // corners differ by more than 15, under a blocking feature, and on the map
    // boundary (the last two columns and the rows that project off the map).
    if (route) {
        const int w = m.width, h = m.height, sea = m.seaLevel;
        const auto at = [&](int x, int z) { return int(m.heights[size_t(std::min(z, h - 1)) * w + std::min(x, w - 1)]); };
        std::vector<uint8_t> open(size_t(w) * h, 0);
        for (int z = 0; z < h; ++z)
            for (int x = 0; x < w - 2; ++x) {
                const int a = at(x, z), b = at(x + 1, z), c = at(x, z + 1), d = at(x + 1, z + 1);
                const int lo = std::min(std::min(a, b), std::min(c, d)), hi = std::max(std::max(a, b), std::max(c, d));
                open[size_t(z) * w + x] = lo > sea && hi - lo <= 15 && !wall[size_t(z) * w + x] && z * 16 - a / 2 >= 0;
            }
        for (int x = 0; x < w; ++x)
            for (int z = h - 1; z > 0 && z * 16 - at(x, z) / 2 > h * 16 - 128; --z) open[size_t(z) * w + x] = open[size_t(z - 1) * w + x] = 0;
        // A vehicle stands at (x, z) when its nine cells are open.
        std::vector<uint8_t> stand(open.size(), 0);
        for (int z = 0; z + 2 < h; ++z)
            for (int x = 0; x + 2 < w; ++x) {
                bool ok = true;
                for (int dz = 0; dz < 3 && ok; ++dz)
                    for (int dx = 0; dx < 3 && ok; ++dx) ok = open[size_t(z + dz) * w + x + dx];
                stand[size_t(z) * w + x] = ok;
            }
        // The place a start's vehicle stands: the nearest one within three cells.
        const auto footing = [&](const std::pair<int, int>& start) {
            int best = -1, bestD = 1 << 30;
            for (int dz = -4; dz <= 2; ++dz)
                for (int dx = -4; dx <= 2; ++dx) {
                    const int x = start.first + dx, z = start.second + dz;
                    if (x < 0 || z < 0 || x >= w || z >= h || !stand[size_t(z) * w + x]) continue;
                    const int dist = (dx + 1) * (dx + 1) + (dz + 1) * (dz + 1);
                    if (dist < bestD) { bestD = dist; best = z * w + x; }
                }
            return best;
        };
        const int first = footing(r.starts[0]);
        joined = first >= 0;
        if (joined) {
            std::vector<int> stack{first};
            stand[size_t(first)] = 2;
            while (!stack.empty()) {
                const int cell = stack.back(); stack.pop_back();
                const int cx = cell % w, cz = cell / w;
                const int next[4] = {cx > 0 ? cell - 1 : -1, cx + 1 < w ? cell + 1 : -1, cz > 0 ? cell - w : -1, cz + 1 < h ? cell + w : -1};
                for (const int nb : next)
                    if (nb >= 0 && stand[size_t(nb)] == 1) { stand[size_t(nb)] = 2; stack.push_back(nb); }
            }
            for (size_t i = 1; i < r.starts.size() && joined; ++i) {
                const int place = footing(r.starts[i]);
                // Its footing, or one beside it that the first start's ground reaches.
                joined = place >= 0 && stand[size_t(place)] == 2;
            }
        }
    }
    return r;
}

}  // namespace

Result generateTa(const Params& p, const hpi::Vfs& vfs) {
    bool joined = true;
    Result r = build(p, vfs, 0, joined);
    // A Lava map whose starts are cut apart is built again without its hills, and
    // then without its lava: the recipe's sliders give way to a map that can be played.
    for (int relax = 1; relax <= 2 && !joined; ++relax) r = build(p, vfs, relax, joined);
    return r;
}

}  // namespace ta::mapgen
