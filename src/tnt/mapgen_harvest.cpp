// The harvested worlds' terrain pieces (mapgen_harvest.h): cut from the install's own
// shipped maps at generation time. Integer-only and in total orders, so every peer
// cuts the same pieces from the same archives.
#include "tnt/mapgen_harvest.h"

#include "hpi/hpi.h"
#include "tdf/tdf.h"
#include "tnt/mapgen.h"
#include "util/virtualpath.h"

#include <algorithm>
#include <cstring>
#include <future>
#include <list>
#include <map>
#include <mutex>
#include <set>
#include <stdexcept>

namespace ta::mapgen::harvest {

namespace {

// Acid .. Wet Desert (mapgen.h order). Reference levels from the shipped maps (TNT sea
// level and the commonest land height): Acid sea 45..75 (median 55) under land 85;
// Crystal 65 / 85; Desert dry, its plain at 3..8 (moved up to 12, so no floor is at
// 0); Ice 55 / 85; Lush 47..48 / 50; Slate a lava world, its chasms 10..45 (20) under
// 73; Urban dry at 80..92 (83); Water World 75 / 85; Wet Desert 60..75 (62) / 85.
const WorldRules kRules[kMapTypes - kSectionWorlds] = {
    // folder, planet, sea, land, maxSeaShare, startsAtSea, seaAbsent, trees, rocks, rockMetal, salvage, extra, treesInSea, seaOre
    {"acid", "Acid", 55, 85, 70, false, 0, "gasplants", nullptr, true, nullptr, nullptr, false, false},
    {"crystal", "Crystal", 65, 85, 70, false, 0, nullptr, "spires", false, nullptr, nullptr, false, true},
    {"desert", "Desert", 0, 12, 70, false, 0, "ruin", "rocks", true, nullptr, nullptr, false, false},
    {"ice", "Ice", 55, 85, 70, false, 0, nullptr, "rocks", false, nullptr, nullptr, false, true},
    {"lush", "Lush", 48, 50, 70, false, 0, "trees", "rocks", true, nullptr, nullptr, false, true},
    {"slate", "Slate", 20, 73, 70, false, 0, nullptr, "rocks", true, nullptr, nullptr, false, false},
    {"urban", "Urban", 0, 83, 70, false, 0, "trees", nullptr, true, "cars;trucks", "green", false, false, "lava"},
    {"water", "Water World", 75, 85, 100, true, 255, "anemones;aquacorals;corals;kelp", nullptr, true, nullptr, nullptr,
     true, true},
    {"wetdesert", "Wet Desert", 62, 85, 70, false, 0, nullptr, "rocks", true, nullptr, nullptr, false, true},
};

constexpr uint64_t kFnvBasis = 1469598103934665603ULL, kFnvPrime = 1099511628211ULL;
void fnv(uint64_t& h, const void* data, size_t n) {
    const auto* p = static_cast<const uint8_t*>(data);
    for (size_t i = 0; i < n; ++i) { h ^= p[i]; h *= kFnvPrime; }
}
void fnv64(uint64_t& h, uint64_t v) {
    uint8_t b[8];
    for (int i = 0; i < 8; ++i) b[i] = uint8_t(v >> (8 * i));
    fnv(h, b, 8);
}
std::string lower(std::string s) {
    for (char& c : s) c = char(std::tolower(static_cast<unsigned char>(c)));
    return s;
}

// A shipped map a harvested world may cut from.
struct Candidate {
    std::string ota, tnt;                       // VFS paths
    uint64_t tntSize = 0, otaHash = 0;
    std::string folder;                         // its planet's feature folder; "" for a blank planet
    std::vector<std::pair<int, int>> starts;    // every schema's StartPos specials, in cells
};
struct Candidates {
    uint64_t digest = kFnvBasis;
    std::vector<Candidate> list;                // in MountSet::key order of the .tnt
};

std::mutex gMutex;
std::map<uint64_t, std::shared_ptr<const Candidates>> gCandidates;   // by the listing's key
std::map<std::pair<uint8_t, uint64_t>, std::shared_future<std::shared_ptr<const Library>>> gLibraries;
struct CachedMap { uint64_t manifest; std::string tnt; std::shared_ptr<const tnt::Map> map; size_t bytes; };
std::list<CachedMap> gMaps;   // most recently used first
constexpr size_t kMapBudget = size_t(128) << 20;

bool harvestedFolder(const std::string& folder) {
    for (const auto& r : kRules) if (folder == r.folder) return true;
    return false;
}

// The archives a candidate may come from: the ones Total Annihilation shipped (the
// GOG Commander Pack's root: the base game, The Core Contingency, Battle Tactics, the
// 3.1 patch and Cavedog's downloadable maps). The install's root is where players
// drop third-party maps (mountRetailRoot mounts every *.hpi, *.ufo and *.ccx there):
// such a map neither feeds a random map nor changes harvestManifest, so it cannot fail
// that player's handshake with a stock install.
bool shippedArchive(const std::string& name) {
    static const char* const kShipped[] = {
        "totala1.hpi", "totala2.hpi", "totala3.hpi", "totala4.hpi", "worlds.hpi", "rev31.gp3",
        "ccdata.ccx", "ccmaps.ccx", "ccmiss.ccx", "btdata.ccx", "btmaps.ccx",
        "tactics1.hpi", "tactics2.hpi", "tactics3.hpi", "tactics4.hpi",
        "tactics5.hpi", "tactics6.hpi", "tactics7.hpi", "tactics8.hpi",
        "cometctr.ufo", "evadrivd.ufo", "example.ufo", "floggen.ufo", "mndsmars.ufo",
    };
    for (const char* s : kShipped) if (name == s) return true;
    return false;
}

// Every candidate in the base mounts' shipped archives. Cached by a key over the
// maps/ listing and the entries' sizes (cheap: no entry is read for it).
std::shared_ptr<const Candidates> candidates(const hpi::Vfs& vfs) {
    std::vector<std::pair<std::string, std::string>> paths;   // key, path
    for (const auto& p : vfs.list("maps", true, true)) {
        const std::string ext = ta::vpath::extension(p);
        if ((ext == ".ota" || ext == ".tnt") && shippedArchive(vfs.archiveNameOf(p, true, true)))
            paths.push_back({hpi::MountSet::key(p), p});
    }
    std::sort(paths.begin(), paths.end());
    uint64_t key = kFnvBasis;
    for (const auto& [k, p] : paths) {
        fnv(key, k.data(), k.size());
        fnv64(key, vfs.sizeOf(p, true, true).value_or(~0ULL));
    }
    {
        std::lock_guard<std::mutex> lock(gMutex);
        if (auto it = gCandidates.find(key); it != gCandidates.end()) return it->second;
    }
    auto out = std::make_shared<Candidates>();
    for (const auto& [k, p] : paths) {
        if (ta::vpath::extension(p) != ".ota") continue;
        const std::string tntPath = ta::vpath::replaceExtension(p, ".tnt");
        const auto tntSize = vfs.sizeOf(tntPath, true, true);
        if (!tntSize || !shippedArchive(vfs.archiveNameOf(tntPath, true, true))) continue;
        const auto bytes = vfs.tryRead(p, true, true);
        if (!bytes) continue;
        Candidate c;
        try {
            const auto root = tdf::parseText(std::string(bytes->begin(), bytes->end()), p);
            const tdf::Node* gh = root.child("globalheader");
            if (!gh) continue;
            const std::string planet = gh->valueOr("planet", "");
            c.folder = planet.empty() ? std::string{} : tnt::taFeatureFolder(planet);
            if (!c.folder.empty() && !harvestedFolder(c.folder)) continue;
            for (int i = 0; i < 16; ++i) {
                const tdf::Node* sc = gh->child("schema " + std::to_string(i));
                const tdf::Node* sp = sc ? sc->child("specials") : nullptr;
                if (!sp) continue;
                for (const std::string& nm : sp->childOrder) {
                    const tdf::Node* one = sp->child(nm);
                    if (!one || lower(one->valueOr("specialwhat", "")).rfind("startpos", 0) != 0) continue;
                    c.starts.push_back({one->intOr("xpos", 0) / 16, one->intOr("zpos", 0) / 16});
                }
            }
        } catch (const std::exception&) { continue; }
        c.ota = p;
        c.tnt = tntPath;
        c.tntSize = *tntSize;
        c.otaHash = kFnvBasis;
        fnv(c.otaHash, bytes->data(), bytes->size());
        out->list.push_back(std::move(c));
    }
    for (const auto& c : out->list) {
        const std::string k = hpi::MountSet::key(c.tnt);
        fnv(out->digest, k.data(), k.size() + 1);
        fnv64(out->digest, c.tntSize);
        fnv64(out->digest, c.otaHash);
    }
    std::lock_guard<std::mutex> lock(gMutex);
    return gCandidates.emplace(key, std::move(out)).first->second;
}

// The game palette's luminance per colour index ((r*3 + g*6 + b) / 10).
std::array<uint8_t, 256> paletteLum(const hpi::Vfs& vfs) {
    std::array<uint8_t, 256> lum{};
    for (int i = 0; i < 256; ++i) lum[size_t(i)] = uint8_t(i);
    if (const auto pal = vfs.tryRead("palettes/palette.pal", true, true); pal && pal->size() >= 1024)
        for (size_t i = 0; i < 256; ++i)
            lum[i] = uint8_t((unsigned((*pal)[i * 4]) * 3 + unsigned((*pal)[i * 4 + 1]) * 6 + (*pal)[i * 4 + 2]) / 10);
    return lum;
}

// Which features folder each feature name is first defined in (lowercased names).
std::map<std::string, std::string> featureOwners(const hpi::Vfs& vfs) {
    std::vector<std::pair<std::string, std::string>> files;
    for (const auto& p : vfs.list("features", true, true))
        if (ta::vpath::extension(p) == ".tdf") files.push_back({hpi::MountSet::key(p), p});
    std::sort(files.begin(), files.end());
    std::map<std::string, std::string> owners;
    for (const auto& [k, p] : files) {
        // features/<folder>/...
        const size_t a = k.find('/'), b = a == std::string::npos ? a : k.find('/', a + 1);
        if (b == std::string::npos) continue;
        const std::string folder = k.substr(a + 1, b - a - 1);
        const auto bytes = vfs.tryRead(p, true, true);
        if (!bytes) continue;
        try {
            const auto root = tdf::parseText(std::string(bytes->begin(), bytes->end()), p);
            for (const auto& name : root.childOrder) owners.emplace(name, folder);
        } catch (const std::exception&) {}
    }
    return owners;
}

std::shared_ptr<const Library> build(uint8_t world, const hpi::Vfs& vfs, const Candidates& cands, int edition) {
    const WorldRules& W = kRules[world - kSectionWorlds];
    const bool dry = W.sea == 0;
    const bool e1 = edition >= 1;   // recipe 15 (editionFor: the dry worlds only)
    const int S = W.sea, L = W.land;
    auto lib = std::make_shared<Library>();
    lib->manifest = cands.digest;
    lib->sea = S; lib->land = L;
    const auto lum = paletteLum(vfs);
    const auto owners = featureOwners(vfs);
    // The features a piece may carry under its tiles (recipes 13 to 16 keep none and
    // lay the world's own; recipe 17 lays the piece's own where the donor drew them,
    // mapgen_ta.cpp): its world's, the extra folder's, and the all-worlds scars --
    // never a wreck, dragon's teeth, a fortification, another world's or an unknown
    // one (another world's art is round them).
    const auto allowed = [&](const std::string& name, bool own) {
        const auto it = owners.find(lower(name));
        if (it == owners.end()) return false;
        if (it->second == W.folder) return true;
        if (own) return false;
        if (W.extraFolder && it->second == W.extraFolder) return true;
        if (it->second != "all worlds") return false;
        const std::string n = lower(name);
        return n.find("drag") == std::string::npos && n.find("teeth") == std::string::npos &&
               n.find("fort") == std::string::npos;
    };
    std::set<uint64_t> seen;   // de-duplication (membership only)
    for (const Candidate& c : cands.list) {
        if (!c.folder.empty() && c.folder != W.folder) continue;
        tnt::Map m;
        try {
            const auto bytes = vfs.tryRead(c.tnt, true, true);
            if (!bytes) continue;
            m = tnt::Map::load(*bytes, c.tnt);
        } catch (const std::exception&) { continue; }
        if (m.width < 64 || m.height < 64 || m.tileCount <= 0 || m.width > 4096 || m.height > 4096) continue;
        const int w = m.width, h = m.height;
        // Whose features the map holds: a blank-planet map joins the world that owns
        // 60% of at least 50; a map of the world whose own are under half of at least
        // 50 is another world's art under this world's name (Trout Farm).
        {
            int total = 0, own = 0, extra = 0;
            for (const uint16_t f : m.features) {
                if (f >= m.featureNames.size()) continue;
                ++total;
                const bool mine = allowed(m.featureNames[f], true);
                own += mine;
                if (!mine && e1 && c.folder.empty() && W.extraFolder) {
                    const auto it = owners.find(lower(m.featureNames[f]));
                    extra += it != owners.end() && it->second == W.extraFolder;
                }
            }
            // Edition 1: a blank-planet map with 50 of the world's features, a tenth of them
            // at least has the extra folder's counted with them (Urban's shipped skirmish
            // maps plant Green's trees in their parks; Crater Islands, all Green's, stays out).
            if (extra > 0 && own >= 50 && own * 10 >= total) own += extra;
            if (c.folder.empty() ? (total < 50 || own * 100 < total * 60) : (total >= 50 && own * 100 < total * 50))
                continue;
        }
        // The map's levels: its sea, and its plain -- the commonest height (of the
        // commonest pair) above the sea within 20 of the world's plain. A map with
        // under a fifth of its land there (Ice's plateau maps) gives only sea pieces.
        const int Sm = dry ? 0 : m.seaLevel;
        int counts[256] = {};
        int landCells = 0;
        for (const uint8_t v : m.heights)
            if (dry || v > Sm) { ++counts[v]; ++landCells; }
        // Edition 1: a dry world's donor plain is its commonest height wherever it
        // stands (Desert's campaign maps stand well above Painted Desert's 3..8).
        const int lo = dry && e1 ? 0 : std::max(dry ? 0 : Sm + 1, L - 20), hi = dry && e1 ? 255 : std::min(255, L + 20);
        int Lm = -1, best = -1, band = 0;
        for (int v = lo; v <= hi; ++v) band += counts[v];
        for (int v = lo; v < hi; ++v)
            if (counts[v] + counts[v + 1] > best) { best = counts[v] + counts[v + 1]; Lm = counts[v + 1] > counts[v] ? v + 1 : v; }
        const bool landOk = landCells > 0 && Lm > Sm && band * 5 >= landCells;
        if (dry && !landOk) continue;
        if (!dry && Sm <= 0 && !landOk) continue;
        // The world's levels from the map's: below the sea scaled to S, sea to plain
        // scaled onto S..L, above the plain as it stands (a dry world: shifted).
        const auto norm = [&](int v) {
            if (dry) return std::clamp(v + (L - Lm), 1, 255);
            if (v <= Sm) return Sm > 0 ? v * S / Sm : S;
            if (!landOk) return std::min(255, S + (v - Sm));
            if (v <= Lm) return S + (v - Sm) * (L - S) / (Lm - Sm);
            return std::min(255, L + v - Lm);
        };
        const uint16_t donor = uint16_t(lib->donors.size());
        Donor d;
        d.tnt = c.tnt;
        d.tileCount = m.tileCount;
        d.seaM = Sm; d.plainM = Lm; d.landOk = landOk;
        const uint32_t tileBase = uint32_t(lib->tileLum.size());
        std::vector<uint64_t> tileHash(size_t(m.tileCount));
        std::vector<uint8_t> tileLum(size_t(m.tileCount));
        for (int t = 0; t < m.tileCount; ++t) {
            const uint8_t* px = m.tileGfx.data() + size_t(t) * 1024;
            uint64_t hh = kFnvBasis;
            fnv(hh, px, 1024);
            tileHash[size_t(t)] = hh;
            uint32_t sum = 0;
            for (int i = 0; i < 1024; ++i) sum += lum[px[i]];
            tileLum[size_t(t)] = uint8_t(sum / 1024);
        }
        std::vector<uint8_t> used(size_t(m.tileCount), 0);
        const auto at = [&](int x, int z) { return int(m.heights[size_t(z) * w + x]); };
        const size_t firstPiece = lib->pieces.size();
        for (int z0 = 16; z0 + 32 <= h - 8; z0 += 16)
            for (int x0 = 16; x0 + 32 <= w - 2; x0 += 16) {
                bool ok = true;
                // No void cell in the window or the ring round it; only the world's features.
                for (int z = z0 - 1; z <= z0 + 32 && ok; ++z)
                    for (int x = x0 - 1; x <= x0 + 32 && ok; ++x) {
                        const uint16_t f = m.features[size_t(z) * w + x];
                        if (f == 0xFFFC) ok = false;
                        else if (x >= x0 && z >= z0 && x < x0 + 32 && z < z0 + 32 && f < 0xFFFB)
                            ok = f < m.featureNames.size() && allowed(m.featureNames[f], false);
                    }
                // Edition 1: a dry world's window holds no cell at or under the donor's own
                // sea (Urban's maps run rivers through their cities: a dry pit here).
                for (int z = z0; z < z0 + 32 && ok && dry && e1 && m.seaLevel > 0; ++z)
                    for (int x = x0; x < x0 + 32 && ok; ++x) ok = at(x, z) > int(m.seaLevel);
                // No start position on it or within 4 cells (a start's ground is made).
                for (const auto& [sx, sz] : c.starts)
                    if (sx >= x0 - 4 && sx < x0 + 36 && sz >= z0 - 4 && sz < z0 + 36) ok = false;
                if (!ok) continue;
                Piece pc;
                for (int z = 0; z < 32; ++z)
                    for (int x = 0; x < 32; ++x) pc.heights[size_t(z) * 32 + x] = uint8_t(norm(at(x0 + x, z0 + z)));
                const auto H = [&](int x, int z) { return int(pc.heights[size_t(z) * 32 + x]); };
                // Cliffs: at least 60% of the cells a vehicle grades (four corners within 15).
                int pass = 0, landC = 0, landPass = 0;
                for (int z = 0; z < 31; ++z)
                    for (int x = 0; x < 31; ++x) {
                        const int a = H(x, z), b = H(x + 1, z), e = H(x, z + 1), f = H(x + 1, z + 1);
                        const int mn = std::min(std::min(a, b), std::min(e, f)), mx = std::max(std::max(a, b), std::max(e, f));
                        const bool p = mx - mn <= 15;
                        pass += p;
                        if (dry || mn > S) { ++landC; landPass += p; }
                    }
                if (pass * 100 < 31 * 31 * 60) continue;
                const auto isLand = [&](int v) { return std::abs(v - L) <= 24 && (dry || v > S); };
                const auto isSea = [&](int v) { return !dry && v <= S - 12; };
                const int corner[4] = {H(0, 0), H(31, 0), H(0, 31), H(31, 31)};
                int pattern = 0;
                for (int k = 0; k < 4 && ok; ++k) {
                    if (isLand(corner[k])) pattern |= 1 << k;
                    else if (!isSea(corner[k])) ok = false;
                }
                if (!ok || (dry && pattern != 15)) continue;
                // Each edge agrees with its corners: all land, all sea, or one shore --
                // land from the land corner, then sea, crossing the sea level once.
                const auto edgeOk = [&](int x0e, int z0e, int dx, int dz, int a, int b) {
                    const bool la = pattern >> a & 1, lb = pattern >> b & 1;
                    int crossings = 0;
                    bool prevLand = la;
                    for (int k = 0; k < 32; ++k) {
                        const int v = H(x0e + dx * k, z0e + dz * k);
                        if (la && lb && !isLand(v)) return false;
                        if (!la && !lb && !isSea(v)) return false;
                        const bool nowLand = v > S;
                        if (nowLand != prevLand) ++crossings;
                        prevLand = nowLand;
                    }
                    return la == lb || crossings == 1;
                };
                if (!edgeOk(0, 0, 1, 0, 0, 1) || !edgeOk(0, 31, 1, 0, 2, 3) || !edgeOk(0, 0, 0, 1, 0, 2) ||
                    !edgeOk(31, 0, 0, 1, 1, 3))
                    continue;
                int mn = 255, mx = 0;
                for (const uint8_t v : pc.heights) { mn = std::min(mn, int(v)); mx = std::max(mx, int(v)); }
                if (pattern == 15) {
                    // Land: no pond (it would be a dry pit on a map without a sea).
                    if (!dry && mn <= S) continue;
                    pc.cls = mx - mn > 10 ? LandHilly : LandFlat;
                } else if (pattern == 0) {
                    pc.cls = mx > S ? SeaIsle : SeaOpen;
                } else {
                    if (landPass * 100 < landC * 85) continue;   // a coast's land is open ground
                    pc.cls = Coast;
                }
                pc.pattern = uint8_t(pattern);
                // Land edges are feathered to the plain over 6 cells, so every piece
                // meets its neighbours at one height, as a section family does.
                const auto feather = [&](int edge) {
                    for (int d = 0; d < 6; ++d)
                        for (int k = 0; k < 32; ++k) {
                            const int x = edge == 2 ? d : edge == 3 ? 31 - d : k;
                            const int z = edge == 0 ? d : edge == 1 ? 31 - d : k;
                            uint8_t& v = pc.heights[size_t(z) * 32 + x];
                            v = uint8_t(L + (int(v) - L) * d / 6);
                        }
                };
                const int edgeCorners[4][2] = {{0, 1}, {2, 3}, {0, 2}, {1, 3}};   // N, S, W, E
                for (int e = 0; e < 4; ++e)
                    if ((pattern >> edgeCorners[e][0] & 1) && (pattern >> edgeCorners[e][1] & 1)) feather(e);
                // Tiles.
                for (int bz = 0; bz < 16 && ok; ++bz)
                    for (int bx = 0; bx < 16 && ok; ++bx) {
                        const uint16_t t = m.tileIndex[size_t(z0 / 2 + bz) * m.blocksX + x0 / 2 + bx];
                        if (t >= m.tileCount) ok = false;
                        pc.tiles[size_t(bz) * 16 + bx] = t;
                    }
                if (!ok) continue;
                uint64_t key = kFnvBasis;
                fnv(key, pc.heights.data(), pc.heights.size());
                for (const uint16_t t : pc.tiles) fnv64(key, tileHash[t]);
                if (!seen.insert(key).second) continue;
                // Its ground and its edges' tiles.
                std::vector<uint8_t> perimeter;
                for (int k = 0; k < 16; ++k) {
                    pc.edgeLum[size_t(k)] = tileLum[pc.tiles[size_t(k)]];
                    pc.edgeLum[size_t(16 + k)] = tileLum[pc.tiles[size_t(15 * 16 + k)]];
                    pc.edgeLum[size_t(32 + k)] = tileLum[pc.tiles[size_t(k * 16)]];
                    pc.edgeLum[size_t(48 + k)] = tileLum[pc.tiles[size_t(k * 16 + 15)]];
                }
                {
                    uint32_t sum = 0;
                    for (const uint16_t t : pc.tiles) sum += tileLum[t];
                    pc.meanLum = uint8_t(sum / 256);
                }
                perimeter.assign(pc.edgeLum.begin(), pc.edgeLum.end());
                std::sort(perimeter.begin(), perimeter.end());
                pc.ground = uint8_t(perimeter[perimeter.size() / 2] / 24);
                pc.donor = donor;
                pc.x0 = uint16_t(x0); pc.z0 = uint16_t(z0);
                for (const uint16_t t : pc.tiles) used[t] = 1;
                d.classes = uint8_t(d.classes | 1u << pc.cls);
                d.patterns = uint16_t(d.patterns | 1u << pattern);
                lib->pieces.push_back(pc);
            }
        if (lib->pieces.size() == firstPiece) continue;
        for (const uint8_t u : used) d.usedTiles += u;
        lib->donors.push_back(std::move(d));
        lib->donorTileBase.push_back(tileBase);
        lib->tileLum.insert(lib->tileLum.end(), tileLum.begin(), tileLum.end());
    }
    // Urban's CITY: the land pieces with more distinct tiles than the median one.
    {
        std::vector<std::pair<int, size_t>> busy;
        for (size_t i = 0; i < lib->pieces.size(); ++i) {
            const Piece& pc = lib->pieces[i];
            if (pc.cls != LandFlat && pc.cls != LandHilly) continue;
            std::vector<uint16_t> t(pc.tiles.begin(), pc.tiles.end());
            std::sort(t.begin(), t.end());
            busy.push_back({int(std::unique(t.begin(), t.end()) - t.begin()), i});
        }
        if (!busy.empty()) {
            std::vector<std::pair<int, size_t>> sorted = busy;
            std::sort(sorted.begin(), sorted.end());
            const int median = sorted[sorted.size() / 2].first;
            for (const auto& [n, i] : busy) lib->pieces[i].busy = n > median;
        }
    }
    if (lib->pieces.empty())
        throw std::runtime_error(std::string("no terrain pieces could be cut from the game's ") + W.planet + " maps");
    return lib;
}

}  // namespace

const WorldRules* rules(uint8_t world) {
    return world >= kSectionWorlds && world < kMapTypes ? &kRules[world - kSectionWorlds] : nullptr;
}

uint8_t seaAbsent(uint8_t world) {
    const WorldRules* r = rules(world);
    return r ? r->seaAbsent : 0;
}

bool hasSourceMaps(uint8_t world, const hpi::Vfs& vfs) {
    const WorldRules* r = rules(world);
    if (!r) return false;
    const auto c = candidates(vfs);
    for (const auto& one : c->list) if (one.folder == r->folder) return true;
    return false;
}

uint64_t manifest(const hpi::Vfs& vfs) { return candidates(vfs)->digest; }

int editionFor(uint8_t world, uint16_t formatVer) {
    const WorldRules* r = rules(world);
    return r && r->sea == 0 && formatVer >= 15 ? 1 : 0;
}

int rawHeight(const Library& lib, const Donor& d, int v) {
    // build()'s norm, from the donor's levels.
    const int S = lib.sea, L = lib.land, Sm = d.seaM, Lm = d.plainM;
    if (S == 0) return std::clamp(v + (L - Lm), 1, 255);
    if (v <= Sm) return Sm > 0 ? v * S / Sm : S;
    if (!d.landOk) return std::min(255, S + (v - Sm));
    if (v <= Lm) return S + (v - Sm) * (L - S) / (Lm - Sm);
    return std::min(255, L + v - Lm);
}

std::shared_ptr<const Library> library(uint8_t world, const hpi::Vfs& vfs, int edition) {
    const WorldRules* r = rules(world);
    if (!r) throw std::runtime_error("not a harvested world");
    // Edition 1 cuts other pieces than 0 on the dry worlds only.
    edition = edition >= 1 && r->sea == 0 ? 1 : 0;
    const auto c = candidates(vfs);
    std::shared_future<std::shared_ptr<const Library>> fut;
    std::promise<std::shared_ptr<const Library>> mine;
    bool builder = false;
    {
        std::lock_guard<std::mutex> lock(gMutex);
        const auto key = std::make_pair(uint8_t(world | edition << 7), c->digest);
        auto it = gLibraries.find(key);
        if (it == gLibraries.end()) {
            fut = mine.get_future().share();
            gLibraries.emplace(key, fut);
            builder = true;
        } else {
            fut = it->second;
        }
    }
    if (builder) {
        try { mine.set_value(build(world, vfs, *c, edition)); }
        catch (...) { mine.set_exception(std::current_exception()); }
    }
    return fut.get();
}

std::shared_ptr<const tnt::Map> donorMap(const hpi::Vfs& vfs, const Library& lib, uint16_t donor) {
    const std::string& path = lib.donors.at(donor).tnt;
    {
        std::lock_guard<std::mutex> lock(gMutex);
        for (auto it = gMaps.begin(); it != gMaps.end(); ++it)
            if (it->manifest == lib.manifest && it->tnt == path) {
                gMaps.splice(gMaps.begin(), gMaps, it);
                return gMaps.front().map;
            }
    }
    const auto bytes = vfs.tryRead(path, true, true);
    if (!bytes) throw std::runtime_error("a random map's source map is gone: " + path);
    auto map = std::make_shared<const tnt::Map>(tnt::Map::load(*bytes, path));
    if (map->tileCount != lib.donors[donor].tileCount)
        throw std::runtime_error("a random map's source map changed: " + path);
    const size_t bytesUsed = map->tileGfx.size() + map->heights.size() * 4 + map->tileIndex.size() * 2;
    std::lock_guard<std::mutex> lock(gMutex);
    gMaps.push_front({lib.manifest, path, map, bytesUsed});
    size_t total = 0;
    for (auto it = gMaps.begin(); it != gMaps.end();) {
        total += it->bytes;
        if (total > kMapBudget && it != gMaps.begin()) it = gMaps.erase(it);
        else ++it;
    }
    return map;
}

void clearCache() {
    std::lock_guard<std::mutex> lock(gMutex);
    gCandidates.clear();
    gLibraries.clear();
    gMaps.clear();
}

}  // namespace ta::mapgen::harvest

namespace ta::mapgen {
uint64_t harvestManifest(const hpi::Vfs& input) {
    hpi::Vfs vfs(&input, true);
    return harvest::manifest(vfs);
}
void clearHarvestCache() { harvest::clearCache(); }
}  // namespace ta::mapgen
