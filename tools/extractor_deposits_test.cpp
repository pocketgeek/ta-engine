// extractor_deposits_test <install> -- every metal deposit of a shipped map takes a
// metal extractor, and a construction vehicle that walks up to one builds it.
//
// King of the Hill (a metal-rich mountain, 93 deposits) and Ashap Plateau (ordinary
// patches). For each map:
//   * placement: every deposit spot the client snaps an extractor to
//     (client/metalspots.h, from World::cellMetal, only where the type can stand,
//     as GameView::metalSpots) passes the build order's test (canPlaceOrder; or
//     clearableForPlacement where only reclaimable features stand on it) for
//     armmex, cormex and the 5x5 armmoho / cormoho. The richest Moho position over
//     five of Ashap Plateau's patches is too steep for it (maxslope 10); the snap
//     took it anyway and the deposit had no Moho, where retail (no snap) takes one
//     a cell or two off that still covers the patch;
//   * the build starts: an armcv (3x3, builddistance 40) told to build an armmex on
//     every deposit, each from the deposit's diagonal corner, puts its site down and
//     works it. MobileBuild's approach ends anywhere in the rectangle round the
//     site (makeBuildOrder), corners included, and TotalA.exe's work stage
//     (0x403e0c..0x403e4a) measures no distance; tickConstruction's centre
//     radius (64 px for a 3x3 site) alone refused the corner (68 px), and the
//     site was dropped 8 s later with no work done -- "the deposit can't be built
//     on", most often with a construction vehicle.
//
// King of the Hill's schemas put MarsMetal03 deposits down at map load (.ota
// [features], TotalA.exe 0x436c30 / 0x423160): two seats play [Schema 0] (Network 1,
// ten starts: no schema has exactly two, so the most starts, 0x436860), eight
// deposits; three seats play [Schema 1] (Network 2, exactly three starts), three
// others, and none of [Schema 0]'s. Each is installed at its cell, stamps 223
// metal under its 3x3 footprint, is a deposit spot an extractor snaps to, takes
// one and pays it.
//
// extractor_deposits_test <install> --all-maps: every schema of every shipped map
// with a [features] block, through the same install (registerMapFeatures): no
// name is unknown, nothing throws, and each record a feature file names went down
// unless retail's install refuses it (an indestructible feature, a road or the
// map edge under its footprint); prints the count per map and schema.

#include "client/metalspots.h"
#include "hpi/hpi.h"
#include "net/lockstep.h"
#include "sim/matchsetup.h"
#include "sim/sim.h"
#include "tdf/tdf.h"
#include "tnt/tnt.h"
#include "util/virtualpath.h"

#include <algorithm>
#include <cstdio>
#include <cstring>
#include <memory>
#include <string>
#include <vector>

using namespace ta;
namespace ms = ta::client::metalspots;

static int g_fail = 0;
static void check(bool ok, const std::string& what) {
    std::printf("  %-74s %s\n", what.c_str(), ok ? "ok" : "FAIL");
    if (!ok) ++g_fail;
}

static std::vector<ms::Spot> spotsFor(const sim::World& w, const sim::UnitType& t, std::vector<uint8_t>& metal) {
    const int mw = w.mapW(), mh = w.mapH();
    metal.assign(size_t(mw) * size_t(mh), 0);
    for (int z = 0; z < mh; ++z)
        for (int x = 0; x < mw; ++x) metal[size_t(z) * size_t(mw) + size_t(x)] = uint8_t(w.cellMetal(x, z));
    // As GameView::metalSpots: only where the type can stand.
    return ms::find({metal.data(), mw, mh, w.surfaceMetal()}, t.footX, t.footZ, [&](int ox, int oz) {
        return w.yardTerrainFits(&t, float(ox * 16 + t.footX * 8), float(oz * 16 + t.footZ * 8));
    });
}

static void runMap(const hpi::Vfs& vfs, const sim::TypeRegistry& reg, const std::string& name, size_t minSpots) {
    std::printf("%s\n", name.c_str());
    sim::World world;
    sim::MatchConfig config;
    config.vfs = &vfs;
    config.mapPath = hpi::findMap(vfs, name);
    check(!config.mapPath.empty(), "the map is in the install");
    if (config.mapPath.empty()) return;
    config.slots.push_back({true, 0, 0, 1.0f, false, false});   // one Arm seat, no enemy
    sim::setupMatch(world, reg, config);
    world.setStartResources(0, 1e6f, 1e6f);   // no build ever waits on the economy here
    int commander = 0;
    for (const auto& u : world.units())
        if (u.alive() && u.player == 0 && u.type && u.type->isBuilder) commander = u.id;
    check(commander != 0, "the Commander stands at its start");

    std::vector<uint8_t> metal;
    for (const char* id : {"armmex", "cormex", "armmoho", "cormoho"}) {
        const sim::UnitType* t = reg.find(id);
        check(t && t->extractsMetal > 0, std::string(id) + " extracts metal");
        if (!t) continue;
        const auto spots = spotsFor(world, *t, metal);
        int refused = 0;
        for (const auto& s : spots) {
            std::vector<int> feats;
            const bool ok = world.canPlaceOrder(t, s.x, s.z, 0, commander) ||
                            (world.clearableForPlacement(t, s.x, s.z, feats, 0) && !feats.empty());
            if (!ok) {
                ++refused;
                int alt = 0;
                for (int dz = -2; dz <= 2; ++dz)
                    for (int dx = -2; dx <= 2; ++dx) alt += world.canPlaceOrder(t, s.x + float(dx) * 16, s.z + float(dz) * 16, 0, commander);
                std::printf("    %s refused on the deposit at cell (%d,%d): ground %s, %d origins within 2 cells pass\n", id, s.ox, s.oz,
                            world.yardTerrainFits(t, s.x, s.z) ? "fits" : "too steep or wet", alt);
            }
        }
        check(spots.size() >= minSpots && refused == 0,
              std::string(id) + ": every deposit spot takes one (" + std::to_string(spots.size() - size_t(refused)) +
              " of " + std::to_string(spots.size()) + ")");
    }

    // The build itself: one armcv per deposit, at the corner cell of the approach
    // rectangle (its footprint touching the site's diagonally), told to build there.
    const sim::UnitType* mex = reg.find("armmex");
    const sim::UnitType* cv = reg.find("armcv");
    check(mex && cv && cv->isBuilder, "armcv builds armmex");
    if (!mex || !cv) return;
    const auto spots = spotsFor(world, *mex, metal);
    std::vector<int> builders;
    for (const auto& s : spots) {
        const float x = float((s.ox - cv->footX) * 16 + cv->footX * 8);
        const float z = float((s.oz - cv->footZ) * 16 + cv->footZ * 8);
        builders.push_back(world.spawn(cv, x, z, std::nullopt, 0, true));
    }
    for (int t = 0; t < 3; ++t) world.tick(1.0f / 30);
    for (size_t i = 0; i < spots.size(); ++i) {
        net::Command c;
        c.kind = net::Cmd::Build;
        c.player = 0;
        c.unitId = builders[i];
        c.x = spots[i].x;
        c.z = spots[i].z;
        std::snprintf(c.type, sizeof c.type, "%s", mex->id.c_str());
        sim::applyCommand(world, reg, c);
    }
    // 20 s: past the 8 s watchdog that dropped the corner's site unworked.
    for (int t = 0; t < 30 * 20; ++t) world.tick(1.0f / 30);
    int built = 0;
    for (size_t i = 0; i < spots.size(); ++i) {
        bool worked = false;
        for (const auto& u : world.units())
            if (u.alive() && u.type == mex && u.player == 0 && u.x.toFloat() == spots[i].x &&
                u.z.toFloat() == spots[i].z && (!u.underConstruction || u.hp.toFloat() > 0)) worked = true;
        if (worked) ++built;
        else std::printf("    no extractor going up on the deposit at cell (%d,%d)\n", spots[i].ox, spots[i].oz);
    }
    check(!spots.empty() && built == int(spots.size()),
          "a construction vehicle at each deposit's corner builds on it (" + std::to_string(built) + " of " +
          std::to_string(spots.size()) + ")");
}

static bool sameName(std::string a, std::string b) {
    std::transform(a.begin(), a.end(), a.begin(), ::tolower);
    std::transform(b.begin(), b.end(), b.begin(), ::tolower);
    return a == b;
}

using Cells = std::vector<std::pair<int, int>>;

static void schemaDeposits(const hpi::Vfs& vfs, const sim::TypeRegistry& reg, int seats, const Cells& cells,
                           const Cells& absent) {
    std::printf("King of the Hill, %d seats: the schema's deposits\n", seats);
    sim::World world;
    sim::MatchConfig config;
    config.vfs = &vfs;
    config.mapPath = hpi::findMap(vfs, "King of the Hill");
    if (config.mapPath.empty()) { check(false, "the map is in the install"); return; }
    for (int i = 0; i < seats; ++i) config.slots.push_back({true, i % 2, i, 1.0f, false, false});
    sim::setupMatch(world, reg, config);
    world.setStartResources(0, 1e6f, 1e6f);
    const auto& installed = world.installedMapFeatures();
    const auto& names = world.mapFeatureNames();
    for (const auto& [x, z] : absent) {
        const uint16_t v = installed[size_t(z) * size_t(world.mapW()) + size_t(x)];
        check(v >= names.size() || !sameName(names[v], "MarsMetal03"),
              "no deposit of the other schema at (" + std::to_string(x) + "," + std::to_string(z) + ")");
    }
    const sim::UnitType* mex = reg.find("armmex");
    check(mex && mex->extractsMetal > 0, "armmex extracts metal");
    if (!mex) return;
    std::vector<uint8_t> metal;
    const auto spots = spotsFor(world, *mex, metal);
    for (const auto& [cx, cz] : cells) {
        const int c[2] = {cx, cz};
        const std::string at = "(" + std::to_string(c[0]) + "," + std::to_string(c[1]) + ")";
        const size_t i = size_t(c[1]) * size_t(world.mapW()) + size_t(c[0]);
        const uint16_t v = i < installed.size() ? installed[i] : 0xffff;
        check(v < names.size() && sameName(names[v], "MarsMetal03"), "MarsMetal03 stands at its cell " + at);
        bool stamped = true;
        for (int dz = 0; dz < 3; ++dz)
            for (int dx = 0; dx < 3; ++dx) stamped = stamped && world.cellMetal(c[0] + dx, c[1] + dz) == 223;
        check(stamped, "its 3x3 footprint carries 223 metal a cell " + at);
        const ms::Spot* spot = nullptr;
        for (const auto& sp : spots)
            if (sp.ox >= c[0] && sp.ox + mex->footX <= c[0] + 3 && sp.oz >= c[1] && sp.oz + mex->footZ <= c[1] + 3) spot = &sp;
        check(spot != nullptr, "an extractor snaps onto it " + at);
        if (!spot) continue;
        int commander = 0;
        for (const auto& u : world.units())
            if (u.alive() && u.player == 0 && u.type && u.type->isBuilder) commander = u.id;
        check(world.canPlaceOrder(mex, spot->x, spot->z, 0, commander), "the build order accepts armmex there " + at);
        const int id = world.spawn(mex, spot->x, spot->z, std::nullopt, 0, true);
        for (int t = 0; t < 30 * 3; ++t) world.tick(1.0f / 30);
        const sim::Unit* u = world.unit(id);
        const float bare = mex->extractsMetal * float(mex->footX * mex->footZ) * float(world.surfaceMetal() + 1);
        const float rich = mex->extractsMetal * float(mex->footX * mex->footZ) * 224.0f;
        check(u && u->alive() && u->books.extractRate == rich && rich > bare,
              "it earns " + std::to_string(u ? u->books.extractRate : 0.0f) + " metal/s (bare ground " +
              std::to_string(bare) + ") " + at);
    }
}

static void allMaps(const hpi::Vfs& vfs, const sim::TypeRegistry& reg) {
    int maps = 0, records = 0, standing = 0;
    for (const std::string& ota : vfs.list("maps")) {
        if (vpath::extension(ota) != ".ota") continue;
        const std::string tnt = vpath::replaceExtension(ota, ".tnt");
        if (!vfs.has(tnt)) continue;
        tdf::Node root;
        try {
            const auto bytes = vfs.read(ota);
            root = tdf::parseText(std::string(bytes.begin(), bytes.end()), ota);
        } catch (const std::exception&) { continue; }
        const tdf::Node* gh = root.child("globalheader");
        if (!gh) continue;
        std::unique_ptr<tnt::Map> map;
        bool counted = false;
        // A schema whose block repeats an earlier one's of this map places the same.
        std::vector<std::pair<std::vector<sim::SchemaFeature>, sim::SchemaFeatureCount>> seen;
        for (int i = 0; i < 16; ++i) {
            const tdf::Node* schema = gh->child("schema " + std::to_string(i));
            const auto features = sim::readSchemaFeatures(schema);
            if (features.empty()) continue;
            int named = 0;
            for (const auto& f : features) named += !f.name.empty();
            std::string what = ota + " [Schema " + std::to_string(i) + "]";
            try {
                if (!map) map = std::make_unique<tnt::Map>(tnt::Map::load(vfs.read(tnt), tnt));
                sim::SchemaFeatureCount n;
                const auto same = std::find_if(seen.begin(), seen.end(), [&](const auto& e) {
                    return e.first.size() == features.size() &&
                           std::equal(features.begin(), features.end(), e.first.begin(), [](const auto& a, const auto& b) {
                               return a.name == b.name && a.x == b.x && a.z == b.z;
                           });
                });
                if (same != seen.end()) n = same->second;
                else {
                    sim::World world;
                    world.setTerrain(map->heights, map->width, map->height, map->seaLevel, &map->features);
                    n = sim::registerMapFeatures(world, *map, vfs, &reg, features);
                    seen.push_back({features, n});
                }
                std::printf("  %-48s %3d records, %3d named, %3d known, %3d placed, %3d stand\n", what.c_str(),
                            n.records, named, n.known, n.placed, n.standing);
                check(n.known == named, what + ": every name is a feature file's");
                // Each known record went down, or retail's install refuses it (and says why).
                for (const auto& r : n.refused) std::printf("    refused: %s\n", r.c_str());
                check(n.placed + int(n.refused.size()) == n.known, what + ": each known record placed or refused by rule");
                records += n.records; standing += n.standing; counted = true;
            } catch (const std::exception& e) {
                check(false, what + ": " + e.what());
            }
        }
        maps += counted;
    }
    std::printf("  %d maps, %d schema feature records, %d standing\n", maps, records, standing);
    check(maps >= 44, "the 44 shipped maps with schema features load");
}

int main(int argc, char** argv) {
    std::printf("extractor_deposits_test\n");
    if (argc < 2) {
        std::printf("usage: extractor_deposits_test <install>\n");
        return 2;
    }
    hpi::Vfs vfs = hpi::mountRetailRoot(argv[1]);
    sim::TypeRegistry reg;
    sim::setupRegistry(reg, vfs);
    if (argc > 2 && std::strcmp(argv[2], "--all-maps") == 0) {
        allMaps(vfs, reg);
        std::printf("%s\n", g_fail ? "FAIL" : "PASS");
        return g_fail ? 1 : 0;
    }
    const Cells network1 = {{41, 268}, {248, 507}, {497, 256}, {264, 29}, {113, 98}, {438, 443}, {422, 110}, {99, 441}};
    const Cells network2 = {{93, 361}, {307, 109}, {391, 394}};
    schemaDeposits(vfs, reg, 2, network1, network2);
    schemaDeposits(vfs, reg, 3, network2, network1);
    runMap(vfs, reg, "King of the Hill", 93);
    runMap(vfs, reg, "Ashap Plateau", 4);
    std::printf("%s\n", g_fail ? "FAIL" : "PASS");
    return g_fail ? 1 : 0;
}
