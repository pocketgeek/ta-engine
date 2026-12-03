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
//
// Version 15 builds the section worlds as version 12 did (every branch of its own is
// under `v15`, a harvested world) and lays the harvested worlds' pieces to hide their
// joins: a piece keeps its donor's own heights, and a neighbour's continuation in its
// donor (the window beside it there) joins it with no seam and is taken first; other
// candidates are measured by the colours of the touching tile edges as well as the
// heights, never overlap a window already laid in the same donor, come from their
// district's donor (the map is shared out among the donors in patches), and do not cut
// art off where nothing can carry it on; coast shores cross each coarse edge at a place
// drawn for it, so a coast wanders; HILLS lies in patches and asks for relief and art;
// Water World has reef patches. Then the joins are feathered (heights) and re-cut along
// their quietest path (tiles, from the pieces' donors). Desert and Urban cut from a
// wider library (harvest::editionFor), and Urban's ore is Lava's bare metal.
//
// Version 16 builds the section worlds as version 12 did still (every branch of its own
// is under `v16`, a harvested world) and the harvested worlds' maps again: once all the
// pieces are laid each cell is picked again against its four neighbours (repick); the
// joins are re-cut four blocks either side with every donor block bringing its own
// heights (not by the starts or on an island), so a cut may cross the shore, and the
// heights are feathered along the cut (featherCut); a join still louder than nine in
// ten lines through the pieces has one of its cells picked again without its piece
// and the joins re-cut (up to three times, the layout with the fewest loud joins
// kept). Urban lays no lawn (greenTile); a map with a sea takes more coast donors,
// asks each coast for a land share drawn per cell and passes over coasts whose drawn
// shore runs straight; HILLS weighs relief by a seed-shuffled bonus; Water World's reef
// cells ask for sea art (TA draws the sea floor from the tiles); ISLANDS prefers the
// larger island pieces. The coarse land and sea corners are version 15's.
//
// Version 17 builds the section worlds as version 12 did still (every branch of its own
// is under `v17`, a harvested world) and the harvested worlds' terrain as version 16
// did, then lays on it the features each piece's donor map drew there: every map block
// knows the donor block its tile came from (provD / provX / provY), so a donor feature
// whose whole footprint's terrain came from the same place in the same donor goes down
// where its art is -- Urban's lamp posts, cars, trucks, buildings and barriers on its
// streets, Lush's foliage and vines, Slate's fog strata, Desert's rocks, Crystal's
// spires. The donors' metal deposits and vents stay behind (METAL and the vents' rule
// lay those, as before); TREES' and ROCKS' categories among the rest are those
// sliders', each carried one standing in for one of the slider's own draws. Water
// World's pieces are picked for the anemones and corals their windows hold (its seam
// scores pass over the reef art they sit on), and every map that carried a blocking
// feature, with a sea or without, is built again without those if they part two land
// starts its ground joins.
#include "tnt/mapgen.h"

#include "hpi/hpi.h"
#include "tdf/tdf.h"
#include "tnt/mapgen_harvest.h"
#include "util/virtualpath.h"

#include <algorithm>
#include <array>
#include <climits>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <map>
#include <memory>
#include <random>
#include <set>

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
// Version 17: `blockers` false builds the map without the blocking features its pieces
// carry, and `cut` says whether those features part two land starts the ground and
// every other feature join (asked of every harvested map that carried one, with a sea
// or without: generateTa builds such a map again without them).
Result build(const Params& p, const hpi::Vfs& vfs, int relax, bool blockers, bool& joined, bool& cut) {
    joined = true;
    cut = false;
    const TaWorld& W = kTaWorlds[p.mapType < kMapTypes ? p.mapType : 0];
    const bool v10 = p.formatVer == 10, v11 = p.formatVer == 11, v12 = !v10 && !v11;
    // A harvested world (only versions 13 to 16 have one): every branch of its own is
    // keyed by this, so they build the section worlds as version 12 did.
    const harvest::WorldRules* HW = harvest::rules(p.mapType);
    const bool harvested = HW != nullptr;
    // Version 15 lays a harvested world's pieces to hide their joins (below); every
    // branch of its own is keyed by this, so the section worlds stay version 12's maps.
    const bool v15 = harvested && p.formatVer >= 15;
    // Version 16 (under v16, a harvested world) re-picks every piece once all are laid,
    // re-cuts the joins across the shore too, keeps Urban's lawns out, takes more coast
    // donors, and asks HILLS and Water World's reefs by art (below).
    const bool v16 = harvested && p.formatVer >= 16;
    // Version 17 (under v17, a harvested world) carries each piece's own features with
    // its terrain: the lamp posts, cars and buildings on Urban's streets, Lush's
    // foliage, Slate's fog strata (below, carried).
    const bool v17 = harvested && p.formatVer >= 17;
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
    std::map<size_t, const tnt::Map*> donorOf;               // library donor -> its map (the chosen ones)
    std::map<uint64_t, size_t> pieceAt;                      // version 15: donor << 32 | x0 << 16 | z0 -> `all` index
    if (!harvested) {
        for (const auto& path : vfs.list(std::string("sections/") + W.sections)) {
            if (ta::vpath::extension(path) != ".sct") continue;
            Sct s;
            try { if (parseSct(vfs.read(path), s, pal)) all.push_back(std::move(s)); } catch (...) {}
        }
    } else {
        lib = harvest::library(p.mapType, vfs, harvest::editionFor(p.mapType, p.formatVer));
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
        if (v16 && waterV > 0) {
            // Version 16: a map with a sea takes more donors with coasts, in the same
            // order, while any corner pattern has fewer than eight coast pieces among
            // them and the budget holds: a few pieces of a pattern lay the same shore
            // down a whole run of coast, which then lines up on the coarse grid.
            std::vector<std::array<int, 16>> coastOf(nd, std::array<int, 16>{});
            for (const harvest::Piece& pc : lib->pieces)
                if (pc.cls == harvest::Coast) ++coastOf[pc.donor][pc.pattern];
            for (const auto& [key, d] : order) {
                if (std::find(chosen.begin(), chosen.end(), d) != chosen.end()) continue;
                if (tiles + lib->donors[d].usedTiles > kTileBudget) continue;
                bool helps = false;
                for (int pt = 1; pt < 15; ++pt) {
                    int have = 0;
                    for (size_t c : chosen) have += coastOf[c][size_t(pt)];
                    helps = helps || (have < 8 && coastOf[d][size_t(pt)] > 0);
                }
                if (!helps) continue;
                chosen.push_back(d);
                tiles += lib->donors[d].usedTiles;
            }
        }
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
        for (size_t k = 0; k < chosen.size(); ++k) donorOf[chosen[k]] = donors[k].get();
        for (const harvest::Piece& pc : lib->pieces) {
            if (!std::binary_search(chosen.begin(), chosen.end(), size_t(pc.donor))) continue;
            Sct s;
            s.w = s.h = 16;
            s.tileMap.resize(256);
            for (size_t i = 0; i < 256; ++i) s.tileMap[i] = uint16_t(local[pc.donor][pc.tiles[i]]);
            s.heights.assign(pc.heights.begin(), pc.heights.end());
            if (v15) {
                // Version 15: the donor's own heights, unfeathered -- a piece that runs
                // on into its donor neighbour keeps the relief across the join, and the
                // other joins are feathered once laid (featherSeams).
                const tnt::Map& dm = *donorOf[pc.donor];
                for (int z = 0; z < 32; ++z)
                    for (int x = 0; x < 32; ++x)
                        s.heights[size_t(z) * 32 + x] = uint8_t(harvest::rawHeight(
                            *lib, lib->donors[pc.donor], dm.heights[size_t(pc.z0 + z) * dm.width + pc.x0 + x]));
                pieceAt[uint64_t(pc.donor) << 32 | uint64_t(pc.x0) << 16 | pc.z0] = all.size();
            }
            s.border = lib->land;
            s.ground = pc.ground;
            all.push_back(std::move(s));
            piece.push_back(&pc);
        }
    }
    const auto isLandPiece = [&](size_t i) { return piece[i]->cls == harvest::LandFlat || piece[i]->cls == harvest::LandHilly; };
    // Version 16, Urban: lawn is kept out of the city (its pieces, and the blocks the
    // joins' re-cut brings in). A donor tile is lawn when its mean colour is green: G
    // over 1.25 times R and over 1.25 times B, and over 50.
    const bool noLawn = v16 && p.mapType == Urban && pal.size() >= 1024;
    std::map<size_t, std::vector<int8_t>> greenOf;   // library donor -> per tile: -1 unknown, 0, 1
    const auto greenTile = [&](size_t d, uint16_t t) -> bool {
        std::vector<int8_t>& g = greenOf[d];
        if (g.empty()) g.assign(size_t(donorOf[d]->tileCount), int8_t(-1));
        if (t >= g.size()) return false;
        if (g[t] < 0) {
            const uint8_t* px = donorOf[d]->tileGfx.data() + size_t(t) * 1024;
            int c[3] = {};
            for (int i = 0; i < 1024; ++i)
                for (int k = 0; k < 3; ++k) c[k] += pal[size_t(px[i]) * 4 + size_t(k)];
            g[t] = int8_t(c[1] * 4 > c[0] * 5 && c[1] * 4 > c[2] * 5 && c[1] > 50 * 1024);
        }
        return g[t] != 0;
    };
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
        if (noLawn) {
            // Version 16, Urban: no piece with lawn in it (more than four blocks whose
            // tile is green), whatever its relief -- Eastside Westside's, Town &
            // Country's and Assault on Suburbia's parks read as green squares among
            // the streets, and no city piece round them carries them on. (Version 15
            // left out only flat pieces far off the flat pieces' brightness.)
            std::vector<size_t> kept;
            for (size_t i : pool) {
                int green = 0;
                for (const uint16_t t : piece[i]->tiles) green += greenTile(piece[i]->donor, t);
                if (green <= 4) kept.push_back(i);
            }
            if (kept.size() >= 16) pool = std::move(kept);
        } else if (v15) {
            // Version 15: no piece of little relief (under 20) more than 20 lighter or
            // darker than the flat pieces' median -- a lawn among Urban's streets, which
            // no piece round it can carry on, reads as a green square (a mesa stays).
            std::vector<int> lums;
            for (size_t i : pool) if (piece[i]->cls == harvest::LandFlat) lums.push_back(piece[i]->meanLum);
            if (!lums.empty()) {
                std::nth_element(lums.begin(), lums.begin() + long(lums.size() / 2), lums.end());
                const int median = lums[lums.size() / 2];
                std::vector<size_t> kept;
                for (size_t i : pool) {
                    const auto [lo, hi] = std::minmax_element(all[i].heights.begin(), all[i].heights.end());
                    if (*hi - *lo >= 20 || std::abs(int(piece[i]->meanLum) - median) <= 20) kept.push_back(i);
                }
                if (kept.size() >= 16) pool = std::move(kept);
            }
        }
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
    // Version 17: what a piece may bring of its donor's features, by lowercased name --
    // every feature of the world's folder and its extra folder (the ones a window may
    // hold: mapgen_harvest.cpp) but metal deposits and vents, which METAL and the vents'
    // own rule lay. A feature of a category the world's TREES or ROCKS lays is that
    // slider's (kind 1, 2); the rest (Urban's lamp posts, cars, trucks and buildings,
    // Lush's foliage, Slate's fog strata, scars) is the terrain's own decor (kind 0).
    struct Carry { Feat ft; uint8_t kind; };
    std::map<std::string, Carry> carry;
    for (int folder = 0; v17 && folder < 2; ++folder) {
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
                    const bool metal = f->numberOr("metal", 0) > 0, hard = f->numberOr("indestructible", 0) != 0;
                    if ((metal && hard) || f->numberOr("geothermal", 0) != 0) continue;
                    const uint8_t kind = worldHas(p.mapType, Slider::Trees) && inList(HW->treeCats, cat)   ? 1
                                         : worldHas(p.mapType, Slider::Rocks) && inList(HW->rockCats, cat) ? 2
                                                                                                            : 0;
                    // Its whole footprint (the slider lists clamp theirs to 8: Urban's
                    // buildings run to 12 x 11, Slate's fog strata to 7 x 14), as the
                    // sim installs it, so no two carried footprints overlap there.
                    carry.emplace(low, Carry{Feat{fname, std::clamp(f->intOr("footprintx", 1), 1, 64),
                                                  std::clamp(f->intOr("footprintz", 1), 1, 64), f->numberOr("blocking", 0) != 0},
                                             kind});
                }
            } catch (...) {}
        }
    }
    // Version 17, Water World: how many of the world's own features (its anemones,
    // corals and kelp: TREES', so none at TREES 0) each piece's window holds whole.
    // Its donors drew some 300 of them over thousands of open-sea windows, nearly all
    // on reef art, which the joins' scores pass over for plain water: without a word
    // for them a map carried none (version 17's first cut). A reef cell weighs the
    // richest of them too, and every cell counts a piece's decor in its favour
    // (seamScore15).
    const bool wantDecor = v17 && p.mapType == WaterWorld;
    std::vector<int> decor(wantDecor ? all.size() : 0, 0);
    if (wantDecor) {
        std::map<size_t, std::vector<Feat>> namesOf;   // library donor -> per feature name: its carried footprint (fx 0: none)
        for (const auto& [d, dm] : donorOf) {
            std::vector<Feat>& v = namesOf[d];
            for (const std::string& n : dm->featureNames) {
                std::string low = n;
                for (char& c : low) c = char(std::tolower(static_cast<unsigned char>(c)));
                const auto it = carry.find(low);
                const uint8_t kind = it == carry.end() ? 0 : it->second.kind;
                const bool on = it != carry.end() && (kind == 1 ? treesV > 0 : kind == 2 ? rocksV > 0 : true);
                v.push_back(on ? it->second.ft : Feat{n, 0, 0, false});
            }
        }
        for (size_t i = 0; i < all.size(); ++i) {
            const harvest::Piece& pc = *piece[i];
            const tnt::Map& dm = *donorOf[pc.donor];
            const std::vector<Feat>& v = namesOf[pc.donor];
            for (int z = 0; z < 32; ++z)
                for (int x = 0; x < 32; ++x) {
                    const uint16_t fv = dm.features[size_t(pc.z0 + z) * size_t(dm.width) + size_t(pc.x0 + x)];
                    if (fv >= v.size() || v[fv].fx == 0) continue;
                    decor[i] += x + v[fv].fx <= 32 && z + v[fv].fz <= 32;
                }
        }
    }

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
    const auto internPx = [&](const uint8_t* px) -> uint16_t {
        uint64_t hsh = 1469598103934665603ULL;
        for (int i = 0; i < 1024; ++i) { hsh ^= px[i]; hsh *= 1099511628211ULL; }
        auto& same = byContent[hsh];
        for (const uint16_t t : same)
            if (std::memcmp(m.tileGfx.data() + size_t(t) * 1024, px, 1024) == 0) return t;
        const uint16_t t = uint16_t(m.tileGfx.size() / 1024);
        m.tileGfx.insert(m.tileGfx.end(), px, px + 1024);
        same.push_back(t);
        return t;
    };
    const auto intern = [&](uint32_t dt) -> uint16_t {
        if (internOf[dt] < 0) internOf[dt] = internPx(donorTile[dt]);
        return uint16_t(internOf[dt]);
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
    int groundLum = 0, seaLum = 0;   // seaLum (version 15): the same of the open-sea pieces
    if (v15) {
        std::vector<uint8_t> lums;
        for (size_t si : byPattern[0]) lums.insert(lums.end(), piece[si]->edgeLum.begin(), piece[si]->edgeLum.end());
        if (!lums.empty()) {
            std::nth_element(lums.begin(), lums.begin() + long(lums.size() / 2), lums.end());
            seaLum = lums[lums.size() / 2];
        }
    }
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
    // Version 15. Each map block remembers where its tile came from (the donor and the
    // block there), and each donor tile's edges are summed up as colours: along each of
    // its four edges, eight 4 x 4 pixel squares' mean RGB (tileEdges, 96 bytes a tile).
    std::vector<int32_t> provD, provX, provY;   // per map block: library donor (-1 none), its block x, z
    if (v15) {
        provD.assign(size_t(m.blocksX) * m.blocksY, -1);
        provX.assign(provD.size(), 0);
        provY.assign(provD.size(), 0);
    }
    std::vector<std::vector<uint8_t>> edgeSig(harvested ? lib->donors.size() : 0), edgeDone(edgeSig.size());
    const auto tileEdges = [&](size_t d, uint16_t t) -> const uint8_t* {
        if (edgeSig[d].empty()) {
            edgeSig[d].assign(size_t(donorOf[d]->tileCount) * 96, 0);
            edgeDone[d].assign(size_t(donorOf[d]->tileCount), 0);
        }
        uint8_t* sig = edgeSig[d].data() + size_t(t) * 96;
        if (!edgeDone[d][t]) {
            edgeDone[d][t] = 1;
            const uint8_t* px = donorOf[d]->tileGfx.data() + size_t(t) * 1024;
            for (int e = 0; e < 4; ++e)   // N, S, W, E
                for (int k = 0; k < 8; ++k) {
                    const int x0 = e == 2 ? 0 : e == 3 ? 28 : k * 4, y0 = e == 0 ? 0 : e == 1 ? 28 : k * 4;
                    int sum[3] = {};
                    for (int y = y0; y < y0 + 4; ++y)
                        for (int x = x0; x < x0 + 4; ++x)
                            for (int c = 0; c < 3; ++c)
                                sum[c] += pal.size() >= 1024 ? pal[size_t(px[y * 32 + x]) * 4 + size_t(c)] : px[y * 32 + x];
                    for (int c = 0; c < 3; ++c) sig[(e * 8 + k) * 3 + c] = uint8_t(sum[c] / 16);
                }
        }
        return sig;
    };
    // How far apart two tiles' facing edges are in colour (edges N 0, S 1, W 2, E 3).
    const auto edgeStep = [](const uint8_t* a, int ea, const uint8_t* b, int eb) {
        int s = 0;
        for (int i = 0; i < 24; ++i) s += std::abs(int(a[ea * 24 + i]) - int(b[eb * 24 + i]));
        return s;
    };
    std::vector<int> timesLaid(all.size(), 0);
    std::map<uint64_t, int> windowsLaid;   // donor << 32 | x0 / 16 << 16 | z0 / 16 -> times laid
    std::vector<size_t> poolSorted = pool;   // the land pieces, for a lookup
    std::sort(poolSorted.begin(), poolSorted.end());
    // A coast's land share for its corner pattern: a shore through the middle of the
    // piece, not one hugging its edge (which lines the coast up on the coarse grid).
    const auto coastShare = [](int pattern) {
        const int corners = (pattern & 1) + (pattern >> 1 & 1) + (pattern >> 2 & 1) + (pattern >> 3 & 1);
        return corners == 1 ? 15 : corners == 2 ? 50 : 85;
    };
    std::vector<int> landShare(all.size(), 0);
    std::vector<std::array<int8_t, 4>> crossAt(all.size(), {-1, -1, -1, -1});   // a coast's shore on each edge
    for (size_t i = 0; i < all.size() && v15; ++i) {
        int n = 0;
        for (const uint8_t v : all[i].heights) n += int(v) > lib->sea;
        landShare[i] = n * 100 / 1024;
        if (piece[i]->cls != harvest::Coast) continue;
        for (int e = 0; e < 4; ++e) {   // N, S, W, E: where along it (west to east, north to south) the land ends
            const auto land = [&](int k) {
                const int hx = e == 2 ? 0 : e == 3 ? 31 : k, hz = e == 0 ? 0 : e == 1 ? 31 : k;
                return int(all[i].heights[size_t(hz) * 32 + hx]) > lib->sea;
            };
            for (int k = 1; k < 32; ++k)
                if (land(k) != land(0)) { crossAt[i][size_t(e)] = int8_t(k); break; }
        }
    }
    // Where a shore should cross each coarse edge: 6 to 26 cells along it, drawn for the
    // edge, so the two cells either side aim at one place and a run of coast wanders
    // instead of lining up on the coarse grid.
    const auto shoreTarget = [&](int x, int z, bool vertical) {
        uint64_t v = (p.seed ^ 0x540e7a46ULL) + (uint64_t(uint32_t(x)) << 33 | uint64_t(uint32_t(z)) << 1 | (vertical ? 1 : 0)) *
                                                    0x9E3779B97F4A7C15ULL;
        v ^= v >> 30; v *= 0xBF58476D1CE4E5B9ULL; v ^= v >> 27; v *= 0x94D049BB133111EBULL; v ^= v >> 31;
        return 6 + int(v % 21);
    };
    // Version 15's score: a neighbour's own continuation in its donor (the window beside
    // it there) joins it with no seam at all and is taken over anything else; another
    // piece is measured along the join by heights and by the colours of the touching
    // tile edges, and never overlaps its neighbour's window in the same donor (the same
    // art twice). A piece laid already counts against itself (repeats show), and a coast
    // whose shore hugs an edge against one through its middle.
    // The coarse cells round a start, whose land is flat (building room).
    const auto nearStartAt = [&](int x, int z) {
        bool nearStart = false;
        for (const auto& [sx, sz] : r.starts)
            nearStart = nearStart || (sx + 20 >= x * 32 && sx - 20 < x * 32 + 32 && sz + 20 >= z * 32 && sz - 20 < z * 32 + 32);
        return nearStart;
    };
    // Version 15: districts. The map is shared out among its donors in patches -- the
    // coarse cells nearest each of a dozen-cell's worth of seeds, each seed a donor
    // drawn by how many pieces it gave -- and a piece from its district's donor is
    // preferred: neighbours come from one map (their art agrees), and the map shows
    // each donor's character somewhere (Urban's suburbs and parks beside its downtown,
    // Desert's mesas beside its sand) instead of whichever art matches best everywhere.
    std::vector<int32_t> district;
    std::vector<size_t> relief(all.size(), 0), shallow(all.size(), 0), art(all.size(), 0), shoalArt(all.size(), 0);
    std::vector<size_t> straightShore(all.size(), 0);   // version 16: its drawn shore's blocks in straight runs
    if (v15) {
        std::map<size_t, size_t> given;   // library donor -> its pieces here
        for (size_t i = 0; i < all.size(); ++i) ++given[piece[i]->donor];
        size_t total = 0;
        for (const auto& [d, n] : given) total += n;
        std::mt19937_64 drng = stream(0xd157c7ULL);
        struct Seed { int x, z; int32_t donor; };
        std::vector<Seed> seeds;
        const int count = std::max(2, gx * gz / 12);
        for (int k = 0; k < count; ++k) {
            Seed sd{int(roll(drng, uint64_t(gx))), int(roll(drng, uint64_t(gz))), -1};
            uint64_t pick = roll(drng, total);
            for (const auto& [d, n] : given) {
                if (pick < n) { sd.donor = int32_t(d); break; }
                pick -= n;
            }
            seeds.push_back(sd);
        }
        district.assign(size_t(gx) * gz, -1);
        for (int z = 0; z < gz; ++z)
            for (int x = 0; x < gx; ++x) {
                int best = INT_MAX;
                for (const Seed& sd : seeds) {
                    const int d2 = (sd.x - x) * (sd.x - x) + (sd.z - z) * (sd.z - z);
                    if (d2 < best) { best = d2; district[size_t(z) * gx + x] = sd.donor; }
                }
            }
        for (size_t i = 0; i < all.size(); ++i) {
            const auto [lo, hi] = std::minmax_element(all[i].heights.begin(), all[i].heights.end());
            relief[i] = size_t(*hi - *lo);
            for (const uint8_t v : all[i].heights) shallow[i] += int(v) <= lib->sea && int(v) > lib->sea / 3;
            shallow[i] = shallow[i] * 100 / 1024;
            // Its art: the blocks whose tiles stand off the family's usual ground.
            const harvest::Piece& pc = *piece[i];
            for (const uint16_t t : pc.tiles)
                art[i] += std::abs(int(lib->tileLum[lib->donorTileBase[pc.donor] + t]) - groundLum) > 10;
            // Version 16: its sea art, the blocks whose tiles stand off the open sea's
            // usual colour (shoals, reefs, the sea floor's rocks): TA draws the sea from
            // the tiles, so a raised floor under plain water shows nothing.
            if (v16)
                for (const uint16_t t : pc.tiles)
                    shoalArt[i] += std::abs(int(lib->tileLum[lib->donorTileBase[pc.donor] + t]) - seaLum) > 12;
            // Version 16: a sea or coast piece's drawn shore -- the block edges between
            // deep water (a tile within 8 of the open sea's brightness) and the rest --
            // in straight runs of six blocks or more: a shore along the window's grid
            // (an ice shelf, a shoal's edge) lays a coast that follows the coarse grid.
            if (v16 && pc.cls != harvest::LandFlat && pc.cls != harvest::LandHilly) {
                const auto deep = [&](int bx, int bz) {
                    return std::abs(int(lib->tileLum[lib->donorTileBase[pc.donor] + pc.tiles[size_t(bz) * 16 + bx]]) - seaLum) <= 8;
                };
                for (int dir = 0; dir < 2; ++dir)
                    for (int l = 1; l < 16; ++l) {
                        int run = 0;
                        for (int k = 0; k <= 16; ++k) {
                            if (k < 16 && (dir ? deep(k, l - 1) != deep(k, l) : deep(l - 1, k) != deep(l, k))) { ++run; continue; }
                            if (run >= 6) straightShore[i] += size_t(run);
                            run = 0;
                        }
                    }
            }
        }
    }
    // What a cell asks of its piece beyond its joins (version 15): kHilly, relief (a
    // HILLS cell: its mesas, dunes and ridges rather than a bump); kReef, risen seabed (Water
    // World's reefs and seamounts: sea floor above a third of the sea level, as its maps hold in places).
    enum Want { kPlain = 0, kHilly = 1, kReef = 2 };
    const auto seamScore15 = [&](size_t si, int x, int z, int want) {
        long score = 8000L * timesLaid[si];
        {   // Any window laid already that overlaps this one in its donor: the same art twice.
            const harvest::Piece& q = *piece[si];
            for (int dz = -1; dz <= 1; ++dz)
                for (int dx = -1; dx <= 1; ++dx) {
                    if (!dx && !dz) continue;
                    const auto it = windowsLaid.find(uint64_t(q.donor) << 32 | uint64_t(q.x0 / 16 + dx) << 16 | uint64_t(q.z0 / 16 + dz));
                    if (it != windowsLaid.end()) score += 8000L * it->second;
                }
        }
        if (district[size_t(z) * gx + x] >= 0 && int32_t(piece[si]->donor) != district[size_t(z) * gx + x]) score += 2000;
        if (v16 && want == kHilly) {
            // Version 16: any piece with real relief (16 or more) is welcome on a HILLS
            // cell, more the more it has (to 80), and the seed shuffles them (up to
            // 2400): version 15 let the few highest of a world win everywhere, so the
            // same mesa stood on every map.
            const harvest::Piece& q = *piece[si];
            uint64_t v = (p.seed ^ 0x4811'1e55ULL) + (uint64_t(q.donor) << 32 | uint64_t(q.x0) << 16 | q.z0) * 0x9E3779B97F4A7C15ULL;
            v ^= v >> 30; v *= 0xBF58476D1CE4E5B9ULL; v ^= v >> 27; v *= 0x94D049BB133111EBULL; v ^= v >> 31;
            score -= (relief[si] >= 16 ? 1600L : 0L) + 25L * long(std::min<size_t>(relief[si], 80)) +
                     4L * long(std::min<size_t>(art[si], 200)) + long(v % 2400);
        } else if (want == kHilly) {
            score -= 50L * long(std::min<size_t>(relief[si], 80)) + 16L * long(std::min<size_t>(art[si], 200));
        }
        if (v16 && want == kReef) score -= 40L * long(std::min<size_t>(shoalArt[si], 120));
        else if (want == kReef) score -= 40L * long(shallow[si]);
        // Version 17, Water World: 100 for each of its own features the window holds (to 8).
        if (wantDecor) score -= 100L * long(std::min(decor[si], 8));
        if (v16 && piece[si]->cls != harvest::SeaIsle) score += 250L * long(straightShore[si]);
        // An island goes onto open sea, all round it: its shoals cut off at its window's
        // edge would show as a square. Shoal art on its edges counts 24 times.
        if (piece[si]->cls == harvest::SeaIsle)
            for (int k = 0; k < 64; ++k) score += 24L * std::max(0, std::abs(int(piece[si]->edgeLum[size_t(k)]) - seaLum) - 6);
        // Version 16: ISLANDS asks for land, so a larger island is preferred (150 a
        // percent of the window above the sea).
        if (v16 && piece[si]->cls == harvest::SeaIsle) score -= 150L * landShare[si];
        const harvest::Piece& a = *piece[si];
        if (a.cls == harvest::Coast) {
            // Version 16: the land share asked of a coast is drawn per cell, up to 20
            // either side of its pattern's (a half for a straight coast), so a run of
            // one pattern goes in and out instead of holding one line.
            int share = coastShare(a.pattern);
            if (v16) {
                uint64_t v = (p.seed ^ 0xc0a57ULL) + (uint64_t(uint32_t(x)) << 32 | uint32_t(z)) * 0x9E3779B97F4A7C15ULL;
                v ^= v >> 30; v *= 0xBF58476D1CE4E5B9ULL; v ^= v >> 27; v *= 0x94D049BB133111EBULL; v ^= v >> 31;
                share = std::clamp(share + int(v % 41) - 20, 8, 92);
            }
            score += 40L * std::abs(landShare[si] - share);
            const int target[4] = {shoreTarget(x, z, false), shoreTarget(x, z + 1, false), shoreTarget(x, z, true),
                                   shoreTarget(x + 1, z, true)};
            for (int e = 0; e < 4; ++e)
                if (crossAt[si][size_t(e)] >= 0) score += 60L * std::abs(crossAt[si][size_t(e)] - target[e]);
        }
        const auto edge = [&](int nx, int nz, int mine, int theirs) {   // edges: N 0, S 1, W 2, E 3
            if (nx < 0 || nz < 0 || nx >= gx || nz >= gz) return;
            const int32_t other = placedAt[size_t(nz) * gx + nx];
            if (other < 0) {
                const bool land = a.cls == harvest::LandFlat || a.cls == harvest::LandHilly;
                const bool open = a.cls == harvest::SeaOpen || a.cls == harvest::SeaIsle;
                if (!land && !open) return;
                // Art the window cut through (a ridge, a building, a seamount) runs into
                // the next cell, which can carry it on only with this piece's
                // continuation in its donor -- a land piece, flat where the cell is a
                // start's ground; open sea for open sea. Art with no way on would stop
                // dead at the join: it counts 24 times.
                const auto it = pieceAt.find(uint64_t(a.donor) << 32 | uint64_t(int(a.x0) + (nx - x) * 32) << 16 |
                                             uint64_t(int(a.z0) + (nz - z) * 32));
                const bool onward =
                    it != pieceAt.end() &&
                    (land ? std::binary_search(poolSorted.begin(), poolSorted.end(), it->second) &&
                                (!nearStartAt(nx, nz) || piece[it->second]->cls == harvest::LandFlat)
                          : piece[it->second]->cls == harvest::SeaOpen || piece[it->second]->cls == harvest::SeaIsle);
                const long weight = onward ? 1 : 24;
                const int usual = land ? groundLum : seaLum;
                for (int k = 0; k < 16; ++k)
                    score += weight * std::max(0, std::abs(int(a.edgeLum[size_t(mine * 16 + k)]) - usual) - 6);
                return;
            }
            const harvest::Piece& b = *piece[size_t(other)];
            if (&a == &b) { score += 1000000; return; }
            if (a.donor == b.donor) {
                const int dx = int(a.x0) - int(b.x0), dz = int(a.z0) - int(b.z0);
                if (dx == (x - nx) * 32 && dz == (z - nz) * 32) { score -= 6000; return; }   // its continuation
                if (std::abs(dx) < 32 && std::abs(dz) < 32) score += 200000;                 // overlapping art
            }
            const auto h = [&](size_t q, int e, int k) {
                const int hx = e == 2 ? 0 : e == 3 ? 31 : k, hz = e == 0 ? 0 : e == 1 ? 31 : k;
                return int(all[q].heights[size_t(hz) * 32 + hx]);
            };
            for (int k = 0; k < 32; ++k) score += 4L * std::abs(h(si, mine, k) - h(size_t(other), theirs, k));
            const auto block = [](int e, int k) { return e == 0 ? k : e == 1 ? 240 + k : e == 2 ? k * 16 : k * 16 + 15; };
            for (int k = 0; k < 16; ++k)
                score += edgeStep(tileEdges(a.donor, a.tiles[size_t(block(mine, k))]), mine,
                                  tileEdges(b.donor, b.tiles[size_t(block(theirs, k))]), theirs);
        };
        edge(x, z - 1, 0, 1);
        edge(x, z + 1, 1, 0);
        edge(x - 1, z, 2, 3);
        edge(x + 1, z, 3, 2);
        return score;
    };
    // Version 15, Water World: a third of the coarse cells, in patches (the lowest of a
    // smoothed random field), are reef ground and take its shallowest open-sea pieces.
    std::vector<uint8_t> reefMask;
    if (v15 && p.mapType == WaterWorld) {
        std::mt19937_64 rrng = stream(0x52454546ULL);
        std::vector<int32_t> field(size_t(gx) * gz);
        for (auto& v : field) v = int32_t(rrng() >> 48);
        for (int pass = 0; pass < 2; ++pass) {
            std::vector<int32_t> next(field.size());
            for (int z = 0; z < gz; ++z)
                for (int x = 0; x < gx; ++x) {
                    int32_t sum = 0, cnt = 0;
                    for (int dz = -1; dz <= 1; ++dz)
                        for (int dx = -1; dx <= 1; ++dx) {
                            const int nx = x + dx, nz = z + dz;
                            if (nx < 0 || nz < 0 || nx >= gx || nz >= gz) continue;
                            sum += field[size_t(nz) * gx + nx]; ++cnt;
                        }
                    next[size_t(z) * gx + x] = sum / cnt;
                }
            field = std::move(next);
        }
        std::vector<std::pair<int32_t, size_t>> rank;
        for (size_t k = 0; k < field.size(); ++k) rank.push_back({field[k], k});
        std::sort(rank.begin(), rank.end());
        reefMask.assign(field.size(), 0);
        for (size_t k = 0; k < rank.size() / 3; ++k) reefMask[rank[k].second] = 1;
    }
    const auto reefAt = [&](int x, int z) { return !reefMask.empty() && reefMask[size_t(z) * gx + x] != 0; };
    // Version 16: the open-sea pieces with the most sea art (over 20 blocks of it), up to
    // 48, which every reef cell also weighs: Water World's donors hold a few dozen among
    // thousands, which a cell's 96 candidates would hardly ever meet.
    std::vector<size_t> reefy;
    if (v16 && !reefMask.empty()) {
        for (size_t si : byPattern[0])
            if (shoalArt[si] > 20) reefy.push_back(si);
        std::stable_sort(reefy.begin(), reefy.end(), [&](size_t a, size_t b) { return shoalArt[a] > shoalArt[b]; });
        if (reefy.size() > 48) reefy.resize(48);
    }
    // Version 17, Water World: the open-sea pieces whose windows hold the most of its
    // own features, up to 48, which every reef cell also weighs (as `reefy`).
    std::vector<size_t> decorous;
    if (wantDecor && !reefMask.empty()) {
        for (size_t si : byPattern[0])
            if (decor[si] > 0) decorous.push_back(si);
        std::stable_sort(decorous.begin(), decorous.end(), [&](size_t a, size_t b) { return decor[a] > decor[b]; });
        if (decorous.size() > 48) decorous.resize(48);
    }
    // `anyLand`: a land cell away from the starts, which takes a neighbour's continuation
    // flat or hilly (a ridge runs on to its end instead of stopping at the cell's edge).
    // Version 16: pieces a cell may no longer take (cell << 32 | `all` index): a join
    // still loud after the re-cut (below).
    std::set<uint64_t> banned;
    // `also` (version 16's second look): the piece the cell has, tried first.
    const auto pickBest15 = [&](const std::vector<size_t>& list, int x, int z, bool anyLand, int want, int32_t also = -1) {
        const size_t n = list.size(), start = pickAt(x, z, n);
        std::vector<size_t> cands;
        if (also >= 0) cands.push_back(size_t(also));
        for (size_t k = 0; k < std::min<size_t>(n, 96); ++k)
            if (also < 0 || list[(start + k) % n] != size_t(also)) cands.push_back(list[(start + k) % n]);
        // And up to 32 more of the district's donor, from the same place on.
        const int32_t home = district[size_t(z) * gx + x];
        for (size_t k = std::min<size_t>(n, 96), more = 0; k < n && more < 32; ++k)
            if (int32_t(piece[list[(start + k) % n]]->donor) == home) { cands.push_back(list[(start + k) % n]); ++more; }
        if (want == kReef)
            for (size_t si : reefy)
                if (std::find(cands.begin(), cands.end(), si) == cands.end()) cands.push_back(si);
        if (want == kReef)
            for (size_t si : decorous)
                if (std::find(cands.begin(), cands.end(), si) == cands.end()) cands.push_back(si);
        // Every laid neighbour's continuation in its donor, when the list has it.
        const int nb[4][2] = {{0, -1}, {0, 1}, {-1, 0}, {1, 0}};
        for (const auto& d : nb) {
            const int nx = x + d[0], nz = z + d[1];
            if (nx < 0 || nz < 0 || nx >= gx || nz >= gz || placedAt[size_t(nz) * gx + nx] < 0) continue;
            const harvest::Piece& b = *piece[size_t(placedAt[size_t(nz) * gx + nx])];
            const int cx = int(b.x0) - d[0] * 32, cz = int(b.z0) - d[1] * 32;
            if (cx < 0 || cz < 0) continue;
            const auto it = pieceAt.find(uint64_t(b.donor) << 32 | uint64_t(cx) << 16 | uint64_t(cz));
            if (it == pieceAt.end() || std::find(cands.begin(), cands.end(), it->second) != cands.end()) continue;
            const bool fits = anyLand ? std::binary_search(poolSorted.begin(), poolSorted.end(), it->second)
                                      : std::find(list.begin(), list.end(), it->second) != list.end();
            if (fits) cands.push_back(it->second);
        }
        size_t best = cands[0];
        long bestScore = LONG_MAX;
        for (const size_t si : cands) {
            if (!banned.empty() && banned.count(uint64_t(size_t(z) * gx + x) << 32 | si)) continue;
            const long sc = seamScore15(si, x, z, want);
            if (sc < bestScore) { bestScore = sc; best = si; }
        }
        return best;
    };
    // Version 16: what each coarse cell asked of its piece, for the second look (repick).
    struct Ask { const std::vector<size_t>* list = nullptr; bool anyLand = false; int want = 0; };
    std::vector<Ask> asked(v16 ? size_t(gx) * size_t(gz) : 0);
    const auto pickBest = [&](const std::vector<size_t>& list, int x, int z, bool anyLand = false, int want = 0) {
        if (v16) asked[size_t(z) * gx + x] = Ask{&list, anyLand, want};
        if (v15) return pickBest15(list, x, z, anyLand, want);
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
        if (v15) {
            ++timesLaid[si];
            const harvest::Piece& pc = *piece[si];
            ++windowsLaid[uint64_t(pc.donor) << 32 | uint64_t(pc.x0 / 16) << 16 | uint64_t(pc.z0 / 16)];
            for (int yy = 0; yy < S; ++yy)
                for (int xx = 0; xx < S; ++xx) {
                    const size_t b = size_t(by + yy) * m.blocksX + bx + xx;
                    provD[b] = pc.donor; provX[b] = pc.x0 / 2 + xx; provY[b] = pc.z0 / 2 + yy;
                }
        }
    };
    // Version 16: a second look. Pieces went down sea and coasts first, then the land,
    // in rows, so each was picked knowing only the neighbours laid before it: a coast
    // never saw the land beside it. Once all are laid, every cell in turn (twice
    // round, or until none changes) is picked again from what it asked, its current
    // piece first, against all four neighbours as they now stand -- but an island
    // piece's cell, which ISLANDS laid (a smaller island would fit the sea round it
    // better, and the slider asks for land).
    const auto repick = [&] {
        for (int round = 0; round < 2; ++round) {
            bool changed = false;
            for (int z = 0; z < gz; ++z)
                for (int x = 0; x < gx; ++x) {
                    const size_t k = size_t(z) * gx + x;
                    const int32_t cur = placedAt[k];
                    if (!asked[k].list || asked[k].list == &isles || cur < 0) continue;
                    const harvest::Piece& pc = *piece[size_t(cur)];
                    const uint64_t window = uint64_t(pc.donor) << 32 | uint64_t(pc.x0 / 16) << 16 | uint64_t(pc.z0 / 16);
                    --timesLaid[size_t(cur)];
                    --windowsLaid[window];
                    placedAt[k] = -1;
                    const size_t best = pickBest15(*asked[k].list, x, z, asked[k].anyLand, asked[k].want, cur);
                    if (best == size_t(cur)) {
                        ++timesLaid[size_t(cur)];
                        ++windowsLaid[window];
                        placedAt[k] = cur;
                        continue;
                    }
                    layPiece(best, x, z);
                    changed = true;
                }
            if (!changed) break;
        }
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
        // Version 15: the hilly cells lie together -- the lowest share of a smoothed
        // random field, as WATER's sea -- so a donor's hills run on over several cells
        // (its mesas, its dunes, a city's blocks) instead of salt-and-pepper squares.
        std::vector<uint8_t> hillyAt;
        if (v15) {
            std::vector<int32_t> field(size_t(gx) * gz);
            for (auto& v : field) v = int32_t(hrng() >> 48);
            for (int pass = 0; pass < 2; ++pass) {
                std::vector<int32_t> next(field.size());
                for (int z = 0; z < gz; ++z)
                    for (int x = 0; x < gx; ++x) {
                        int32_t sum = 0, cnt = 0;
                        for (int dz = -1; dz <= 1; ++dz)
                            for (int dx = -1; dx <= 1; ++dx) {
                                const int nx = x + dx, nz = z + dz;
                                if (nx < 0 || nz < 0 || nx >= gx || nz >= gz) continue;
                                sum += field[size_t(nz) * gx + nx]; ++cnt;
                            }
                        next[size_t(z) * gx + x] = sum / cnt;
                    }
                field = std::move(next);
            }
            std::vector<std::pair<int32_t, size_t>> rank;
            for (size_t k = 0; k < field.size(); ++k) rank.push_back({field[k], k});
            std::sort(rank.begin(), rank.end());
            hillyAt.assign(field.size(), 0);
            for (size_t k = 0; k < rank.size() * size_t(share) / 100; ++k) hillyAt[rank[k].second] = 1;
        }
        for (int z = 0; z < gz; ++z)
            for (int x = 0; x < gx; ++x) {
                const bool hilly = v15 ? hillyAt[size_t(z) * gx + x] != 0 : int(roll(hrng, 100)) < share;
                if (used[size_t(z * S) * m.blocksX + x * S]) continue;
                const bool nearStart = nearStartAt(x, z);
                const bool rough = hilly && !nearStart;
                layPiece(pickBest(rough ? hillyLand : flatLand, x, z, !nearStart, rough ? kHilly : kPlain), x, z);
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
    // Version 15: two blocks either side of a join are contiguous when their tiles lie
    // side by side in one donor (a piece and its continuation): no seam there.
    const auto contiguous = [&](size_t a, size_t b, int dx, int dz) {
        return provD[a] >= 0 && provD[a] == provD[b] && provX[b] == provX[a] + dx && provY[b] == provY[a] + dz;
    };
    // Version 15: the heights across every join that is no continuation are feathered:
    // the six cells either side move toward the two edge cells' mean, less as they go,
    // so the art's own relief rides on a slope instead of a step (the pieces keep their
    // donor's heights, unfeathered; build() smoothed only three cells of sea seams).
    const auto featherSeams = [&] {
        const int w = m.width;
        const auto feather = [&](int x0, int z0, int dx, int dz) {   // (x0, z0) the first cell past the join
            const int a = m.heights[size_t(z0 - dz) * w + x0 - dx], b = m.heights[size_t(z0) * w + x0];
            const int t = (a + b) / 2;
            for (int d = 0; d < 6; ++d) {
                uint8_t& va = m.heights[size_t(z0 - dz * (1 + d)) * w + x0 - dx * (1 + d)];
                uint8_t& vb = m.heights[size_t(z0 + dz * d) * w + x0 + dx * d];
                va = uint8_t(std::clamp(int(va) + (t - a) * (6 - d) / 6, 0, 255));
                vb = uint8_t(std::clamp(int(vb) + (t - b) * (6 - d) / 6, 0, 255));
            }
        };
        for (int x = 1; x < gx; ++x)
            for (int z = 0; z < m.height; ++z) {
                const size_t bl = size_t(z / 2) * m.blocksX + x * S - 1;
                if (!contiguous(bl, bl + 1, 1, 0)) feather(x * 32, z, 1, 0);
            }
        for (int zc = 1; zc < gz; ++zc)
            for (int x = 0; x < m.width; ++x) {
                const size_t bl = size_t(zc * S - 1) * m.blocksX + x / 2;
                if (!contiguous(bl, bl + m.blocksX, 0, 1)) feather(x, zc * 32, 0, 1);
            }
    };
    // Version 16: the heights are feathered after the re-cut, along the cut it left --
    // every block border whose two blocks do not lie side by side in one donor -- each
    // as featherSeams does a straight join, across it (up to six cells either side, as
    // many as the map's edge leaves).
    const auto featherCut = [&] {
        const int w = m.width, h = m.height;
        const auto feather = [&](int x0, int z0, int dx, int dz) {   // (x0, z0) the first cell past the border
            const int a = m.heights[size_t(z0 - dz) * w + x0 - dx], b = m.heights[size_t(z0) * w + x0];
            if (a == b) return;
            const int t = (a + b) / 2;
            const int n = std::min(6, dx ? std::min(x0, w - x0) : std::min(z0, h - z0));
            for (int d = 0; d < n; ++d) {
                uint8_t& va = m.heights[size_t(z0 - dz * (1 + d)) * w + x0 - dx * (1 + d)];
                uint8_t& vb = m.heights[size_t(z0 + dz * d) * w + x0 + dx * d];
                va = uint8_t(std::clamp(int(va) + (t - a) * (n - d) / n, 0, 255));
                vb = uint8_t(std::clamp(int(vb) + (t - b) * (n - d) / n, 0, 255));
            }
        };
        // Not where either block lies on an island piece's cell: the island keeps its
        // shore (its ring of sea is narrow, and the re-cut brought no land into it).
        const auto isle = [&](int bx, int by) {
            const int32_t at = placedAt[size_t(by / S) * gx + bx / S];
            return at >= 0 && piece[size_t(at)]->cls == harvest::SeaIsle;
        };
        for (int by = 0; by < m.blocksY; ++by)
            for (int bx = 1; bx < m.blocksX; ++bx) {
                const size_t bl = size_t(by) * m.blocksX + bx - 1;
                if (!contiguous(bl, bl + 1, 1, 0) && !isle(bx - 1, by) && !isle(bx, by))
                    for (int j = 0; j < 2; ++j) feather(bx * 2, by * 2 + j, 1, 0);
            }
        for (int by = 1; by < m.blocksY; ++by)
            for (int bx = 0; bx < m.blocksX; ++bx) {
                const size_t bl = size_t(by - 1) * m.blocksX + bx;
                if (!contiguous(bl, bl + m.blocksX, 0, 1) && !isle(bx, by - 1) && !isle(bx, by))
                    for (int i = 0; i < 2; ++i) feather(bx * 2 + i, by * 2, 0, 1);
            }
    };
    // Version 15: every join's tiles are re-cut along the quietest path. Two pieces
    // from different places meet in a straight line where their art jumps; but each
    // piece's art runs on in its donor past the window. So along each join, within
    // three blocks either side, each row of blocks (each column, on a join across) takes
    // its west piece's art up to some block and its east piece's from there -- the
    // west piece's run on into the east cell from its donor, or the east piece's back
    // into the west -- the cut chosen for the whole join at once (it moves by at most a
    // block from row to row) so the colour steps it makes, across it and between rows,
    // sum the least. A donor block may stand in only where its donor has it and its
    // heights agree with the map's (the same side of the sea, within 12), or where both
    // lie under the sea (it then brings its depths). The map keeps
    // within the 16384-tile budget the donors were chosen under: past it a block keeps its own.
    //
    // Version 16 cuts within four blocks either side, and away from the starts' cells a
    // donor block always brings its own heights, so the cut may cross the shore, a
    // chasm's rim or a ridge as the art does (the heights are feathered along the cut
    // afterwards, featherCut); by the starts and on an island piece's cell the version-15
    // rule holds, so a start's ground stays flat and an island keeps its ring of sea.
    // Urban's re-cut brings no lawn (greenTile).
    const auto quiltSeams = [&] {
        const int w = m.width, bw = m.blocksX;
        const int sea = m.seaLevel;
        struct Opt { int32_t d, x, y; };
        // A block whose coarse cell is round a start, or an island piece's: its heights
        // stay the map's (a start's ground stays flat, an island keeps its ring of sea).
        const auto keepsHeights = [&](int bx, int by) {
            if (!v16 || nearStartAt(bx / S, by / S)) return true;
            const int32_t at = placedAt[size_t(by / S) * gx + bx / S];
            return at >= 0 && piece[size_t(at)]->cls == harvest::SeaIsle;
        };
        const auto validOpt = [&](const Opt& o, int bx, int by) {
            if (o.d < 0) return false;
            const tnt::Map& dm = *donorOf[size_t(o.d)];
            // Never the donor's last rows and columns, which no window takes (the rows
            // a map's foot hides, the columns past its right edge).
            if (o.x < 0 || o.y < 0 || o.x * 2 + 2 > dm.width - 2 || o.y * 2 + 2 > dm.height - 8) return false;
            if (dm.tileIndex[size_t(o.y) * dm.blocksX + o.x] >= dm.tileCount) return false;
            if (noLawn && greenTile(size_t(o.d), dm.tileIndex[size_t(o.y) * dm.blocksX + o.x])) return false;
            if (!keepsHeights(bx, by)) {
                for (int j = 0; j < 2; ++j)
                    for (int i = 0; i < 2; ++i)
                        if (dm.features[size_t(o.y * 2 + j) * dm.width + o.x * 2 + i] == 0xFFFC) return false;
                return true;
            }
            bool near = true, under = sea > 0;
            for (int j = 0; j < 2; ++j)
                for (int i = 0; i < 2; ++i) {
                    const size_t dc = size_t(o.y * 2 + j) * dm.width + o.x * 2 + i;
                    if (dm.features[dc] == 0xFFFC) return false;
                    const int hd = harvest::rawHeight(*lib, lib->donors[size_t(o.d)], dm.heights[dc]);
                    const int hm = m.heights[size_t(by * 2 + j) * w + bx * 2 + i];
                    near = near && std::abs(hd - hm) <= 12 && (sea <= 0 || (hd > sea) == (hm > sea));
                    under = under && hd <= sea && hm <= sea;
                }
            return near || under;
        };
        const auto sigOf = [&](const Opt& o) {
            const tnt::Map& dm = *donorOf[size_t(o.d)];
            return tileEdges(size_t(o.d), dm.tileIndex[size_t(o.y) * dm.blocksX + o.x]);
        };
        // The colour step between two options side by side (b east of a, or south when
        // across): none when they lie side by side in their donor.
        const auto stepCost = [&](const Opt& a, const Opt& b, bool across) {
            if (a.d < 0 || b.d < 0) return 0;
            if (a.d == b.d && b.x == a.x + (across ? 0 : 1) && b.y == a.y + (across ? 1 : 0)) return 0;
            return edgeStep(sigOf(a), across ? 1 : 3, sigOf(b), across ? 0 : 2);
        };
        constexpr int kBandMax = 4;
        const int kBand = v16 ? 4 : 3, kCuts = 2 * kBand + 1;
        constexpr long kInf = LONG_MAX / 4;
        // One join: `across` false is a north-south join west of block column `line`, its
        // rows `from` .. from + 15; true is an east-west join north of block row `line`.
        const auto quilt = [&](int line, int from, bool across) {
            const auto blockAt = [&](int along, int k) {   // k: offset from the join, -kBand .. kBand - 1
                return across ? std::make_pair(along, line + k) : std::make_pair(line + k, along);
            };
            const auto provAt = [&](int bx, int by) {
                const size_t b = size_t(by) * bw + bx;
                return Opt{provD[b], provX[b], provY[b]};
            };
            // Per row r and offset k: the block's own art, and the west (north) and east
            // (south) pieces' art carried on to it.
            Opt own[16][2 * kBandMax], west[16][2 * kBandMax], east[16][2 * kBandMax];
            bool okW[16][2 * kBandMax], okE[16][2 * kBandMax];
            for (int r = 0; r < 16; ++r) {
                const auto [wx, wy] = blockAt(from + r, -1);
                const auto [ex, ey] = blockAt(from + r, 0);
                const Opt aw = provAt(wx, wy), ae = provAt(ex, ey);
                for (int k = -kBand; k < kBand; ++k) {
                    const auto [bx, by] = blockAt(from + r, k);
                    const int i = k + kBand;
                    own[r][i] = provAt(bx, by);
                    west[r][i] = k < 0 ? own[r][i] : Opt{aw.d, aw.x + (across ? 0 : k + 1), aw.y + (across ? k + 1 : 0)};
                    east[r][i] = k >= 0 ? own[r][i] : Opt{ae.d, ae.x + (across ? 0 : k), ae.y + (across ? k : 0)};
                    okW[r][i] = k < 0 || validOpt(west[r][i], bx, by);
                    okE[r][i] = k >= 0 || validOpt(east[r][i], bx, by);
                }
            }
            // A cut c (0 .. kCuts - 1): offsets under c - kBand take the west art.
            const auto optOf = [&](int r, int i, int c) { return i < c ? west[r][i] : east[r][i]; };
            const auto rowCost = [&](int r, int c) -> long {
                for (int i = 0; i < 2 * kBand; ++i)
                    if (i < c ? !okW[r][i] : !okE[r][i]) return kInf;
                // The step at the cut, between the last west block and the first east one.
                const auto [bx0, by0] = blockAt(from + r, c - kBand - 1);
                const auto [bx1, by1] = blockAt(from + r, c - kBand);
                const Opt a = c == 0 ? provAt(bx0, by0) : west[r][c - 1];
                const Opt b = c == kCuts - 1 ? provAt(bx1, by1) : east[r][c];
                return long(stepCost(a, b, across)) + std::abs(c - kBand);   // the straight join on a tie
            };
            const auto between = [&](int r, int c0, int c1) -> long {   // rows r and r + 1
                long s = 0;
                for (int i = 0; i < 2 * kBand; ++i) s += stepCost(optOf(r, i, c0), optOf(r + 1, i, c1), !across);
                return s;
            };
            long cost[16][2 * kBandMax + 1];
            int8_t back[16][2 * kBandMax + 1];
            for (int c = 0; c < kCuts; ++c) { cost[0][c] = rowCost(0, c); back[0][c] = -1; }
            for (int r = 1; r < 16; ++r)
                for (int c = 0; c < kCuts; ++c) {
                    cost[r][c] = kInf; back[r][c] = int8_t(c);
                    const long here = rowCost(r, c);
                    if (here >= kInf) continue;
                    for (int c0 = std::max(0, c - 1); c0 <= std::min(kCuts - 1, c + 1); ++c0) {
                        if (cost[r - 1][c0] >= kInf) continue;
                        const long v = cost[r - 1][c0] + between(r - 1, c0, c) + here;
                        if (v < cost[r][c]) { cost[r][c] = v; back[r][c] = int8_t(c0); }
                    }
                }
            int c = kBand;   // the straight join (every option its own) is always open
            for (int k = 0; k < kCuts; ++k)
                if (cost[15][k] < cost[15][c]) c = k;
            if (cost[15][c] >= kInf) return;
            for (int r = 15; r >= 0; --r) {
                for (int i = 0; i < 2 * kBand; ++i) {
                    const Opt o = optOf(r, i, c);
                    const auto [bx, by] = blockAt(from + r, i - kBand);
                    const size_t b = size_t(by) * bw + bx;
                    if (o.d == provD[b] && o.x == provX[b] && o.y == provY[b]) continue;
                    if (m.tileGfx.size() / 1024 >= 16384) continue;   // the tile budget
                    const tnt::Map& dm = *donorOf[size_t(o.d)];
                    m.tileIndex[b] = internPx(dm.tileGfx.data() + size_t(dm.tileIndex[size_t(o.y) * dm.blocksX + o.x]) * 1024);
                    provD[b] = o.d; provX[b] = o.x; provY[b] = o.y;
                    // Under the sea a block brings its own depths with it (a shoal's art
                    // on a deep floor would lie): both are under the sea, as validOpt asked.
                    // Version 16 brings them everywhere but round the starts.
                    const bool own = !keepsHeights(bx, by);
                    for (int j = 0; j < 2; ++j)
                        for (int i = 0; i < 2; ++i) {
                            uint8_t& hm = m.heights[size_t(by * 2 + j) * w + bx * 2 + i];
                            const int hd = harvest::rawHeight(*lib, lib->donors[size_t(o.d)],
                                                              dm.heights[size_t(o.y * 2 + j) * dm.width + o.x * 2 + i]);
                            if (own || (sea > 0 && int(hm) <= sea && hd <= sea)) hm = uint8_t(hd);
                        }
                }
                if (r > 0) c = back[r][c];
            }
        };
        for (int x = 1; x < gx; ++x)
            for (int z = 0; z < gz; ++z) quilt(x * S, z * S, false);
        for (int z = 1; z < gz; ++z)
            for (int x = 0; x < gx; ++x) quilt(z * S, x * S, true);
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
                if (harvested) { layPiece(pickBest(list, x, z, false, pt == 0 && reefAt(x, z) ? kReef : kPlain), x, z); continue; }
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
            if (any && !v15) smoothSeams();   // version 15: featherSeams, once all is laid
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
    if (v16) {
        // Version 16: the second look, then the re-cut. Then each join is measured as
        // the map shows it: per row, the largest colour step across a block border within
        // four blocks of it (as far as the re-cut moves it), summed over the join's 16
        // rows; and so is the line through the middle of every piece, where the donors'
        // own art runs on. A join louder than nine in ten middle lines has one of its two
        // cells -- the one that fits its neighbours worse -- picked again without its
        // piece, from the map as it was before the re-cut, and the joins are re-cut; up to
        // three times, keeping the layout with the fewest loud joins (the first on a tie).
        repick();
        struct Snap { std::vector<uint16_t> tiles; std::vector<uint8_t> heights; std::vector<int32_t> d, x, y; };
        const auto snap = [&] { return Snap{m.tileIndex, m.heights, provD, provX, provY}; };
        const auto restore = [&](const Snap& sn) {
            m.tileIndex = sn.tiles; m.heights = sn.heights; provD = sn.d; provX = sn.x; provY = sn.y;
        };
        Snap pre = snap();
        quiltSeams();
        const int bw = m.blocksX;
        const auto blockSig = [&](size_t b) -> const uint8_t* {
            if (provD[b] < 0) return nullptr;
            const tnt::Map& dm = *donorOf[size_t(provD[b])];
            return tileEdges(size_t(provD[b]), dm.tileIndex[size_t(provY[b]) * dm.blocksX + provX[b]]);
        };
        const auto stepBetween = [&](size_t a, size_t b, bool across) {
            const uint8_t* sa = blockSig(a);
            const uint8_t* sb = blockSig(b);
            return sa && sb ? edgeStep(sa, across ? 1 : 3, sb, across ? 0 : 2) : 0;
        };
        // A line's loudness: `across` false the border west of block column `line`, rows
        // from .. from + 15; true the border north of block row `line`.
        const auto loudness = [&](int line, int from, bool across) {
            long sum = 0;
            for (int r = from; r < from + 16; ++r) {
                int mx = 0;
                for (int b = line - 4; b <= line + 4; ++b)
                    mx = std::max(mx, across ? stepBetween(size_t(b - 1) * bw + r, size_t(b) * bw + r, true)
                                             : stepBetween(size_t(r) * bw + b - 1, size_t(r) * bw + b, false));
                sum += mx;
            }
            return sum;
        };
        struct Join { int line, from; bool across; };
        std::vector<Join> joins, middles;
        for (int x = 0; x < gx; ++x)
            for (int z = 0; z < gz; ++z) {
                middles.push_back({x * S + S / 2, z * S, false});
                middles.push_back({z * S + S / 2, x * S, true});
                if (x > 0) joins.push_back({x * S, z * S, false});
                if (z > 0) joins.push_back({z * S, x * S, true});
            }
        const auto loudJoins = [&] {
            std::vector<long> mid;
            for (const Join& j : middles) mid.push_back(loudness(j.line, j.from, j.across));
            std::sort(mid.begin(), mid.end());
            const long p90 = mid.empty() ? LONG_MAX : mid[mid.size() * 9 / 10];
            std::vector<Join> loud;
            for (const Join& j : joins)
                if (loudness(j.line, j.from, j.across) > p90) loud.push_back(j);
            return loud;
        };
        std::vector<Join> loud = loudJoins();
        size_t fewest = loud.size();
        Snap best = snap();
        for (int round = 0; round < 3 && !loud.empty(); ++round) {
            std::vector<uint8_t> again(size_t(gx) * gz, 0);
            bool any = false;
            for (const Join& j : loud) {
                // The two cells either side.
                const int ax = j.across ? j.from / S : j.line / S - 1, az = j.across ? j.line / S - 1 : j.from / S;
                const int bx = j.across ? ax : ax + 1, bz = j.across ? az + 1 : az;
                const size_t ka = size_t(az) * gx + ax, kb = size_t(bz) * gx + bx;
                // Never a HILLS cell's piece (its relief is what the slider asked for, and
                // the pieces that fit best are the flattest) nor an island's.
                const auto fit = [&](size_t k, int x, int z) {
                    return asked[k].list && asked[k].list != &isles && asked[k].want != kHilly && placedAt[k] >= 0
                               ? seamScore15(size_t(placedAt[k]), x, z, asked[k].want) : LONG_MIN;
                };
                const long fa = fit(ka, ax, az), fb = fit(kb, bx, bz);
                if (fa == LONG_MIN && fb == LONG_MIN) continue;
                const size_t k = fa > fb ? ka : kb;
                banned.insert(uint64_t(k) << 32 | uint64_t(placedAt[k]));
                again[k] = 1;
                any = true;
            }
            if (!any) break;
            restore(pre);
            for (int z = 0; z < gz; ++z)
                for (int x = 0; x < gx; ++x) {
                    const size_t k = size_t(z) * gx + x;
                    if (!again[k]) continue;
                    const int32_t cur = placedAt[k];
                    const harvest::Piece& pc = *piece[size_t(cur)];
                    --timesLaid[size_t(cur)];
                    --windowsLaid[uint64_t(pc.donor) << 32 | uint64_t(pc.x0 / 16) << 16 | uint64_t(pc.z0 / 16)];
                    placedAt[k] = -1;
                    layPiece(pickBest15(*asked[k].list, x, z, asked[k].anyLand, asked[k].want), x, z);
                }
            pre = snap();
            quiltSeams();
            loud = loudJoins();
            if (loud.size() < fewest) { fewest = loud.size(); best = snap(); }
        }
        restore(best);
        featherCut();
        // The tiles only a layout not kept used are dropped (the map's tiles stay in the
        // order they were first laid).
        std::vector<int32_t> keep(m.tileGfx.size() / 1024, -1);
        for (const uint16_t t : m.tileIndex) keep[t] = 0;
        std::vector<uint8_t> gfx;
        for (size_t t = 0; t < keep.size(); ++t)
            if (keep[t] == 0) {
                keep[t] = int32_t(gfx.size() / 1024);
                gfx.insert(gfx.end(), m.tileGfx.begin() + long(t * 1024), m.tileGfx.begin() + long(t * 1024 + 1024));
            }
        if (gfx.size() != m.tileGfx.size()) {
            for (uint16_t& t : m.tileIndex) t = uint16_t(keep[t]);
            m.tileGfx = std::move(gfx);
        }
    } else if (v15) {
        featherSeams();
        quiltSeams();
    }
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
    // Version 15: Urban's land ore is Lava's bare metal (its ore folder), silver ore in
    // dark pits that reads as scrap on a street, where Green's ore sits in a ring of grass.
    const bool oreFolder = v15 && HW->oreFolder;
    for (int folder = 0; harvested && folder < 3; ++folder) {
        const char* name = folder == 0 ? HW->folder : folder == 1 ? HW->extraFolder : oreFolder ? HW->oreFolder : nullptr;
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
                    const bool landOre = metal && hard && low.find("glyph") == std::string::npos &&
                                         low.find("aquaore") == std::string::npos;
                    if (folder == 1) {   // the extra folder: its trees, and from version 14 its land ore
                        if (!metal && inList(HW->treeCats, cat)) trees.push_back(ft);
                        else if (p.formatVer >= 14 && !oreFolder && landOre) patches.push_back(ft);
                        continue;
                    }
                    if (folder == 2) {   // the ore folder (version 15): its land ore only
                        if (landOre) patches.push_back(ft);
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
    std::vector<uint8_t> carriedWall;   // version 17: the cells under a carried blocking feature (for `cut`)
    // A harvested map with no sea is checked the same way (its hills and features
    // were cut from maps nobody drew for this one).
    bool seaCells = false;
    for (size_t i = 0; i < m.heights.size() && m.seaLevel > 0 && !seaCells; ++i) seaCells = m.heights[i] <= m.seaLevel;
    const bool route = (v12 && lavaWorld(p.mapType) && m.seaLevel > 0) || (harvested && !seaCells);
    if (route || v17) wall.assign(taken.size(), 0);
    if (v17) carriedWall.assign(taken.size(), 0);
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
    // Version 17: each piece brings its donor's own features with its terrain -- Urban's
    // lamp posts, cars, trucks, buildings and barriers, Lush's foliage and vines, Slate's
    // fog strata, Water World's anemones and corals, Crystal's spires -- where the donor
    // drew them (a map cell's block came from a donor block: provD / provX / provY, the
    // re-cut's stand-ins included). A feature goes down when its whole footprint's terrain
    // came from the same place in the same donor (one that straddles a join or a re-cut
    // seam, where its art is cut, is left out), on the side of the sea it stood on there,
    // inside the map, clear of every feature and deposit laid before it, of the starts'
    // ground and -- a blocking one -- of 16 cells round each start; and not at all, if
    // blocking, on a map built again to join its starts (relax 2) or because the carried
    // blockers parted two of them (`blockers` false: `cut`, below). Only the world's own
    // and its extra folder's features come (a wreck, dragon's teeth or another world's
    // art the re-cut brought stays behind: no window holds one, mapgen_harvest.cpp), and
    // not the donor's metal deposits or vents (METAL and the vents' rule lay those). A
    // feature of TREES' or ROCKS' categories is that slider's: all of them come from the
    // middle setting up, a share below it (a per-cell draw), none at NONE; and each one
    // stands in for one of the slider's own draws within its middle setting's count, so
    // the slider lays what the donors' leave short of that and adds above it. Everything
    // else comes whatever the sliders say: it is the terrain's own.
    long treeCredit = 0, rockCredit = 0;
    bool carriedBlock = false;
    if (v17) {
        const int w = m.width, h = m.height, bw = m.blocksX;
        const auto source = [&](int x, int z, int32_t& d, int& dx, int& dz) {
            const size_t b = size_t(z / 2) * size_t(bw) + size_t(x / 2);
            d = provD[b];
            dx = provX[b] * 2 + (x & 1);
            dz = provY[b] * 2 + (z & 1);
            return d >= 0;
        };
        const auto share = [&](int x, int z) {   // the cell's draw, 0..127
            uint64_t v = (p.seed ^ 0xca7713e5ULL) + (uint64_t(uint32_t(x)) << 32 | uint32_t(z)) * 0x9E3779B97F4A7C15ULL;
            v ^= v >> 30; v *= 0xBF58476D1CE4E5B9ULL; v ^= v >> 27; v *= 0x94D049BB133111EBULL; v ^= v >> 31;
            return int(v % 128);
        };
        for (int z = 0; z < h; ++z)
            for (int x = 0; x < w; ++x) {
                int32_t d; int dx, dz;
                if (!source(x, z, d, dx, dz)) continue;
                const tnt::Map& dm = *donorOf[size_t(d)];
                if (dx >= dm.width || dz >= dm.height) continue;
                const uint16_t fv = dm.features[size_t(dz) * size_t(dm.width) + size_t(dx)];
                if (fv >= dm.featureNames.size()) continue;
                std::string low = dm.featureNames[fv];
                for (char& c : low) c = char(std::tolower(static_cast<unsigned char>(c)));
                const auto it = carry.find(low);
                if (it == carry.end()) continue;
                const Feat& ft = it->second.ft;
                const uint8_t kind = it->second.kind;
                const int sv = kind == 1 ? treesV : kind == 2 ? rocksV : 255;
                if (kind && (sv == 0 || (sv < 128 && share(x, z) >= sv))) continue;
                if (ft.blocks && (relax >= 2 || !blockers)) continue;
                if (x < 2 || z < 2 || x + ft.fx + 2 >= w || z + ft.fz + 2 >= h) continue;
                bool ok = true;
                for (int v = 0; v < ft.fz && ok; ++v)
                    for (int u = 0; u < ft.fx && ok; ++u) {
                        int32_t d2; int ex, ez;
                        ok = source(x + u, z + v, d2, ex, ez) && d2 == d && ex == dx + u && ez == dz + v && ex < dm.width &&
                             ez < dm.height && taken[size_t(z + v) * size_t(w) + size_t(x + u)] == 0;
                        if (!ok) break;
                        const int hd = harvest::rawHeight(*lib, lib->donors[size_t(d)], dm.heights[size_t(ez) * size_t(dm.width) + size_t(ex)]);
                        ok = (int(m.heights[size_t(z + v) * size_t(w) + size_t(x + u)]) > int(m.seaLevel)) == (hd > lib->sea);
                    }
                for (const auto& [sx, sz] : r.starts)
                    ok = ok && !(ft.blocks && x <= sx + 16 && x + ft.fx > sx - 16 && z <= sz + 16 && z + ft.fz > sz - 16);
                if (!ok || !place(ft, x, z, false, true)) continue;
                if (ft.blocks)   // apart from the other features' wall: `cut` weighs it alone
                    for (int v = 0; v < ft.fz; ++v)
                        for (int u = 0; u < ft.fx; ++u) {
                            const size_t c = size_t(z + v) * size_t(w) + size_t(x + u);
                            wall[c] = 0;
                            carriedWall[c] = 1;
                            carriedBlock = true;
                        }
                treeCredit += kind == 1;
                rockCredit += kind == 2;
            }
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
        // Version 17: the woods of the middle setting's count, whose trees the donors' own stand in for.
        const int credited = v17 ? int(cells * std::min(treesV, 128) / (2048 * 255)) : 0;
        for (int k = 0; k < woods; ++k) {
            const int cx = rollIn(rng, 4, m.width - 6), cz = rollIn(rng, 4, m.height - 6);
            const int n = rollIn(rng, 6, 24), radius = rollIn(rng, 3, 8);
            for (int j = 0; j < n; ++j) {
                // Three draws, in a stated order. Version 10 made them as arguments of
                // one call, which its builds (GCC) evaluated last to first.
                size_t tree; int dx, dz;
                if (v10) { dz = rollIn(rng, -radius, radius); dx = rollIn(rng, -radius, radius); tree = size_t(roll(rng, trees.size())); }
                else { tree = size_t(roll(rng, trees.size())); dx = rollIn(rng, -radius, radius); dz = rollIn(rng, -radius, radius); }
                if (k < credited && treeCredit > 0) { --treeCredit; continue; }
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
        const int credited = v17 ? int(cells * std::min(rocksV, 128) / (per * 255)) : 0;   // as the trees'
        for (int k = 0; k < count; ++k) {
            size_t rock; int x, z;   // as the trees: version 10's order is its builds'
            if (v10) { z = rollIn(rng, 4, m.height - 8); x = rollIn(rng, 4, m.width - 8); rock = size_t(roll(rng, rocks.size())); }
            else { rock = size_t(roll(rng, rocks.size())); x = rollIn(rng, 4, m.width - 8); z = rollIn(rng, 4, m.height - 8); }
            if (k < credited && rockCredit > 0) { --rockCredit; continue; }
            place(rocks[rock], x, z, false);
        }
    }
    // Lava (version 12): does every start reach the first over the ground? As
    // TotalA.exe grades a cell for a vehicle (TANKSH3: a 3 x 3 footprint, MaxSlope 15,
    // docs/retail-pathfinding.md 1.3) on a lava world: a cell is closed when its
    // lowest corner is at or under the sea level (the lava block, 1.7), when its four
    // corners differ by more than 15, under a blocking feature, and on the map
    // boundary (the last two columns and the rows that project off the map).
    //
    // Version 17 asks it of every harvested map that carried a blocking feature, with a
    // sea or without (Urban's buildings, Crystal's spires, Ice's chunks): a pair of land
    // starts the ground and the other features join but the carried features part is
    // `cut` (a start in the sea, Water World's, has no footing and is not asked). A map
    // asked `joined` (above) is asked it of its ground and other features alone.
    if (route || (v17 && carriedBlock)) {
        const int w = m.width, h = m.height, sea = m.seaLevel;
        const auto at = [&](int x, int z) { return int(m.heights[size_t(std::min(z, h - 1)) * w + std::min(x, w - 1)]); };
        // Each place a vehicle stands, by the piece of ground it reaches (-1: none), with
        // the carried features' cells closed too or not.
        const auto reach = [&](bool carried) {
            std::vector<uint8_t> open(size_t(w) * h, 0);
            for (int z = 0; z < h; ++z)
                for (int x = 0; x < w - 2; ++x) {
                    const int a = at(x, z), b = at(x + 1, z), c = at(x, z + 1), d = at(x + 1, z + 1);
                    const int lo = std::min(std::min(a, b), std::min(c, d)), hi = std::max(std::max(a, b), std::max(c, d));
                    const size_t k = size_t(z) * w + x;
                    open[k] = lo > sea && hi - lo <= 15 && !wall[k] && !(carried && carriedWall[k]) && z * 16 - a / 2 >= 0;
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
            std::vector<int32_t> part(open.size(), -1);
            int32_t parts = 0;
            std::vector<int> stack;
            for (size_t first = 0; first < stand.size(); ++first) {
                if (!stand[first] || part[first] >= 0) continue;
                part[first] = parts;
                stack.push_back(int(first));
                while (!stack.empty()) {
                    const int cell = stack.back(); stack.pop_back();
                    const int cx = cell % w, cz = cell / w;
                    const int next[4] = {cx > 0 ? cell - 1 : -1, cx + 1 < w ? cell + 1 : -1, cz > 0 ? cell - w : -1, cz + 1 < h ? cell + w : -1};
                    for (const int nb : next)
                        if (nb >= 0 && stand[size_t(nb)] && part[size_t(nb)] < 0) { part[size_t(nb)] = parts; stack.push_back(nb); }
                }
                ++parts;
            }
            return part;
        };
        // The ground a start's vehicle stands on: the nearest place within three cells (-1: none).
        const auto footing = [&](const std::vector<int32_t>& part, const std::pair<int, int>& start) {
            int best = -1, bestD = 1 << 30;
            for (int dz = -4; dz <= 2; ++dz)
                for (int dx = -4; dx <= 2; ++dx) {
                    const int x = start.first + dx, z = start.second + dz;
                    if (x < 0 || z < 0 || x >= w || z >= h || part[size_t(z) * w + x] < 0) continue;
                    const int dist = (dx + 1) * (dx + 1) + (dz + 1) * (dz + 1);
                    if (dist < bestD) { bestD = dist; best = z * w + x; }
                }
            return best < 0 ? -1 : part[size_t(best)];
        };
        const std::vector<int32_t> ground = reach(false);
        std::vector<int32_t> under(r.starts.size());
        for (size_t i = 0; i < r.starts.size(); ++i) under[i] = footing(ground, r.starts[i]);
        if (route) {
            // Every start on the first one's ground.
            joined = under[0] >= 0;
            for (size_t i = 1; i < r.starts.size() && joined; ++i) joined = under[i] == under[0];
        }
        if (v17 && carriedBlock) {
            const std::vector<int32_t> carried = reach(true);
            std::vector<int32_t> now(r.starts.size());
            for (size_t i = 0; i < r.starts.size(); ++i) now[i] = footing(carried, r.starts[i]);
            for (size_t i = 0; i < r.starts.size(); ++i)
                for (size_t j = i + 1; j < r.starts.size(); ++j)
                    cut = cut || (under[i] >= 0 && under[i] == under[j] && (now[i] < 0 || now[i] != now[j]));
        }
    }
    return r;
}

}  // namespace

Result generateTa(const Params& p, const hpi::Vfs& vfs) {
    bool joined = true, cut = false;
    Result r = build(p, vfs, 0, true, joined, cut);
    // Version 17: a map whose carried blocking features part its land starts is built
    // again without them (the rest of what its pieces carry stays).
    if (cut) r = build(p, vfs, 0, false, joined, cut);
    // A Lava map whose starts are cut apart is built again without its hills, and
    // then without its lava: the recipe's sliders give way to a map that can be played.
    for (int relax = 1; relax <= 2 && !joined; ++relax) {
        r = build(p, vfs, relax, true, joined, cut);
        if (cut) r = build(p, vfs, relax, false, joined, cut);
    }
    return r;
}

}  // namespace ta::mapgen
