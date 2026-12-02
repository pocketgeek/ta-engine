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
// Geothermal plants (geothermal()): refused on bare ground, accepted on King of the
// Hill's vents, built there by an armcv, making energy, the vent outliving them.
//
// King of the Hill's schemas put MarsMetal03 deposits down at map load (.ota
// [features], TotalA.exe 0x436c30 / 0x423160): two seats play [Schema 0] (Network 1,
// ten starts: no schema has exactly two, so the most starts, 0x436860), eight
// deposits; three seats play [Schema 1] (Network 2, exactly three starts), three
// others, and none of [Schema 0]'s. Each is installed at its cell, stamps 223
// metal under its 3x3 footprint, is a deposit spot an extractor snaps to, takes
// one and pays it.
//
// One schema plays: its starts are where the seats open and its features are the
// ones that go down (0x436c30 reads the picked schema's [specials] and [features]).
// Lava Run with four seats plays [Schema 1] (Network 2, exactly four starts): its
// four starts and twelve deposits, none of [Schema 0]'s 31. Painted Desert with two
// plays [Schema 1] (Network 2, exactly two starts, no features): none of [Schema
// 0]'s seven deposits, though that schema has the most starts.
//
// extractor_deposits_test <install> --all-maps: every schema of every shipped map
// with a [features] block, through the same install (registerMapFeatures): no
// name is unknown, nothing throws, and 1689 of the 1706 records stand; the 17 the
// install refuses are the named ones (an indestructible feature or the map edge
// under the footprint). A feature with a 3D object is centred on its cell
// (anchor XPos - footprintx/2, ZPos - footprintz/2, TotalA.exe 0x42321d..0x423246):
// FIREBASE's 2x2 DragonsTeeth and EXP1AC02's 3x3 Corfhlt_dead / 4x4 cormls_dead
// wrecks stand at their shifted anchors. Prints the count per map and schema.

#include "client/featureart.h"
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
#include <cstdlib>
#include <cstring>
#include <iterator>
#include <map>
#include <memory>
#include <set>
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

// The lobby's full-window map (client/bigmapview.cpp) draws the plane
// installedMapFeaturePlane builds from readMapSchemaFeatures for the seats: it is
// the plane, and the names, the game installs (World::installedMapFeatures).
static void previewMatchesGame(const hpi::Vfs& vfs, const sim::World& world, const std::string& path, int seats) {
    const tnt::Map map = tnt::Map::load(vfs.read(path), path);
    const auto plane = sim::installedMapFeaturePlane(map, vfs, sim::readMapSchemaFeatures(vfs, path, seats));
    check(plane.cells == world.installedMapFeatures() && plane.names == world.mapFeatureNames(),
          "the lobby's map view shows the features the game places");
}

// The lobby's full-window map draws every feature of that plane: a 3D-object one
// (a wreck, dragon's teeth: `object=`, no GAF art) from its model
// (client/featureart.h), found in every feature folder the game reads. Aqua
// Verdigris' one schema puts down 345 DragonsTeeth (features/all worlds, object
// armdrag); before, the view looked art up in the planet's folder only and kept
// GAF features, so it drew none of them.
static void previewDrawsModels(const hpi::Vfs& vfs, const sim::TypeRegistry& reg, const std::string& name,
                               int seats, int expectModels) {
    std::printf("%s, %d seats: the lobby's map view draws the schema's 3D features\n", name.c_str(), seats);
    const std::string path = hpi::findMap(vfs, name);
    if (path.empty()) { check(false, "the map is in the install"); return; }
    sim::World world;
    sim::MatchConfig config;
    config.vfs = &vfs;
    config.mapPath = path;
    for (int i = 0; i < seats; ++i) config.slots.push_back({true, i % 2, i, 1.0f, false, false});
    sim::setupMatch(world, reg, config);
    previewMatchesGame(vfs, world, path, seats);
    const tnt::Map map = tnt::Map::load(vfs.read(path), path);
    const auto plane = sim::installedMapFeaturePlane(map, vfs, sim::readMapSchemaFeatures(vfs, path, seats));
    const auto defs = featureart::loadDefs(vfs);
    featureart::Painter painter(vfs);
    std::map<std::string, featureart::Image::Kind> kind;
    int objects = 0, models = 0, undrawn = 0;
    for (const uint16_t v : plane.cells) {
        if (v >= plane.names.size()) continue;
        std::string key = plane.names[v];
        std::transform(key.begin(), key.end(), key.begin(), ::tolower);
        const auto def = defs.find(key);
        if (def == defs.end()) { ++undrawn; continue; }
        auto it = kind.find(key);
        if (it == kind.end()) it = kind.emplace(key, painter.image(def->second).kind).first;
        const bool gafArt = !def->second.filename.empty() && !def->second.seqname.empty();
        if (!gafArt && !def->second.object.empty()) ++objects;
        if (it->second == featureart::Image::Kind::Model) ++models;
        if (it->second == featureart::Image::Kind::None) ++undrawn;
    }
    std::printf("    %d 3D-object features stand, %d drawn from their model, %d not drawn\n", objects, models,
                undrawn);
    check(models == objects && objects == expectModels,
          "every 3D-object feature standing is drawn from its model (" + std::to_string(models) + " of " +
              std::to_string(objects) + ", expected " + std::to_string(expectModels) + ")");
    check(undrawn == 0, "every feature standing has a picture");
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
    previewMatchesGame(vfs, world, config.mapPath, seats);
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
        // The nearest Commander's player builds it: a schema's deposits lie by its
        // starts, so another seat's would be in that Commander's reach.
        int commander = 0, owner = 0;
        float nearest = 0;
        for (const auto& u : world.units())
            if (u.alive() && u.type && u.type->isBuilder) {
                const float dx = u.x.toFloat() - spot->x, dz = u.z.toFloat() - spot->z, d = dx * dx + dz * dz;
                if (!commander || d < nearest) { commander = u.id; owner = u.player; nearest = d; }
            }
        world.setStartResources(owner, 1e6f, 1e6f);
        check(world.canPlaceOrder(mex, spot->x, spot->z, owner, commander), "the build order accepts armmex there " + at);
        const int id = world.spawn(mex, spot->x, spot->z, std::nullopt, owner, true);
        for (int t = 0; t < 30 * 3; ++t) world.tick(1.0f / 30);
        const sim::Unit* u = world.unit(id);
        const float bare = mex->extractsMetal * float(mex->footX * mex->footZ) * float(world.surfaceMetal() + 1);
        const float rich = mex->extractsMetal * float(mex->footX * mex->footZ) * 224.0f;
        check(u && u->alive() && u->books.extractRate == rich && rich > bare,
              "it earns " + std::to_string(u ? u->books.extractRate : 0.0f) + " metal/s (bare ground " +
              std::to_string(bare) + ") " + at);
    }
}

// Geothermal plants (a TA yard map with a 'G' cell: armgeo, corgeo) on King of the
// Hill's vents (MarsVent*, TDF geothermal=1). TotalA.exe's building test 0x47d2e0
// needs some 'G' cell on a geothermal feature (0x47d684..0x47d711, refused at
// 0x47d769): the plant is refused on bare ground its terrain takes, accepted on a
// vent; a construction vehicle told to build one off a vent puts no site down, on
// one it builds it and the base makes 250 energy a second more; killed at a low severity
// the plant asks for armgeo_heap (Killed's corpsetype 2, 0x486360), whose install the
// indestructible vent refuses, and the vent outlives the plant and takes another.
static void geothermal(const hpi::Vfs& vfs, const sim::TypeRegistry& reg) {
    std::printf("King of the Hill: geothermal plants on the vents\n");
    sim::World world;
    sim::MatchConfig config;
    config.vfs = &vfs;
    config.mapPath = hpi::findMap(vfs, "King of the Hill");
    if (config.mapPath.empty()) { check(false, "the map is in the install"); return; }
    config.slots.push_back({true, 0, 0, 1.0f, false, false});
    sim::setupMatch(world, reg, config);
    world.setStartResources(0, 1e6f, 1e6f);
    const sim::UnitType* geo = reg.find("armgeo");
    const sim::UnitType* corgeo = reg.find("corgeo");
    const sim::UnitType* solar = reg.find("armsolar");
    check(geo && corgeo && solar && geo->needsGeothermal() && corgeo->needsGeothermal() && !solar->needsGeothermal(),
          "armgeo and corgeo need a vent (their 'G' yard), armsolar does not");
    if (!geo || !corgeo || !solar) return;
    const auto vents = world.geothermalCells();
    for (const auto& [vx, vz] : vents)
        std::printf("    vent at (%d,%d), %zu armgeo origins\n", vx, vz, world.geothermalOrigins(geo, vx, vz).size());
    check(vents.size() >= 4, std::to_string(vents.size()) + " geothermal cells (the TNT's MarsVents)");
    int commander = 0;
    for (const auto& u : world.units())
        if (u.alive() && u.player == 0 && u.type && u.type->isBuilder) commander = u.id;
    check(commander != 0, "the Commander stands at its start");
    if (!commander || vents.empty()) return;

    // Bare ground the plant's terrain test takes, 10+ cells from every vent.
    int bare = 0, bareRefused = 0;
    for (int oz = 2; oz + geo->footZ < world.mapH() - 1; oz += 7)
        for (int ox = 2; ox + geo->footX < world.mapW() - 1; ox += 7) {
            bool far = true;
            for (const auto& [vx, vz] : vents) far = far && (std::abs(vx - ox) > 10 || std::abs(vz - oz) > 10);
            const float x = float(ox * 16 + geo->footX * 8), z = float(oz * 16 + geo->footZ * 8);
            if (!far || !world.yardTerrainFits(geo, x, z) || !world.canPlace(solar, x, z, 0)) continue;
            ++bare;
            bareRefused += !world.canPlace(geo, x, z, 0) && !world.canPlaceOrder(geo, x, z, 0, commander) &&
                           !world.canPlace(corgeo, x, z, 0);
        }
    check(bare > 20 && bareRefused == bare, "a geothermal plant is refused on bare ground a solar plant takes (" +
                                                std::to_string(bareRefused) + " of " + std::to_string(bare) + ")");
    int onVent = 0, ventsTaken = 0;
    for (const auto& [vx, vz] : vents) {
        const auto origins = world.geothermalOrigins(geo, vx, vz);
        bool any = false;
        for (const auto& [ox, oz] : origins) {
            const float x = float(ox * 16 + geo->footX * 8), z = float(oz * 16 + geo->footZ * 8);
            any = any || world.canPlaceOrder(geo, x, z, 0, commander);
        }
        onVent += !origins.empty();
        ventsTaken += any;
    }
    check(onVent > 0 && ventsTaken == onVent, "a vent whose ground takes the plant takes it (" + std::to_string(ventsTaken) +
                                                  " of " + std::to_string(onVent) + ")");

    // A construction vehicle (armcv: armgeo is on its menu, not the Commander's) by the
    // first vent: off it, no site; on it, the plant.
    const sim::UnitType* cv = reg.find("armcv");
    std::pair<int, int> vent{-1, -1};
    for (const auto& [vx, vz] : vents)
        if (vent.first < 0 && !world.geothermalOrigins(geo, vx, vz).empty()) vent = {vx, vz};
    if (!cv || vent.first < 0) { check(false, "armcv and a vent that takes a plant"); return; }
    const auto [ox, oz] = world.geothermalOrigins(geo, vent.first, vent.second).front();
    const float gx = float(ox * 16 + geo->footX * 8), gz = float(oz * 16 + geo->footZ * 8);
    // Its footprint touching the site's at the top-left corner, as runMap's.
    const int builder = world.spawn(cv, float((ox - cv->footX) * 16 + cv->footX * 8),
                                    float((oz - cv->footZ) * 16 + cv->footZ * 8), std::nullopt, 0, true);
    for (int t = 0; t < 3; ++t) world.tick(1.0f / 30);
    auto order = [&](float x, float z) {
        net::Command c;
        c.kind = net::Cmd::Build;
        c.player = 0;
        c.unitId = builder;
        c.x = x;
        c.z = z;
        std::snprintf(c.type, sizeof c.type, "%s", geo->id.c_str());
        sim::applyCommand(world, reg, c);
    };
    auto plantAt = [&](float x, float z) -> const sim::Unit* {
        for (const auto& u : world.units())
            if (u.alive() && u.type == geo && u.x.toFloat() == x && u.z.toFloat() == z) return &u;
        return nullptr;
    };
    auto plants = [&] {
        int n = 0;
        for (const auto& u : world.units()) n += u.alive() && u.type == geo;
        return n;
    };
    // Off the vent: the nearest origin with no vent under it whose ground a solar
    // plant takes.
    float offX = 0, offZ = 0;
    for (int r = 5; r < 20 && offX == 0; ++r)
        for (int dz = -r; dz <= r && offX == 0; ++dz)
            for (int dx = -r; dx <= r && offX == 0; ++dx) {
                const float x = float((ox + dx) * 16 + geo->footX * 8), z = float((oz + dz) * 16 + geo->footZ * 8);
                bool vented = false;
                for (int j = 0; j < geo->footZ; ++j)
                    for (int i = 0; i < geo->footX; ++i) vented = vented || world.geothermalAt(ox + dx + i, oz + dz + j);
                if (!vented && world.yardTerrainFits(geo, x, z) && world.canPlace(solar, x, z, 0)) { offX = x; offZ = z; }
            }
    check(offX != 0 && !world.canPlaceOrder(geo, offX, offZ, 0, builder),
          "beside the vent, ground a solar plant takes refuses the plant");
    order(offX, offZ);
    for (int t = 0; t < 30 * 5; ++t) world.tick(1.0f / 30);
    check(offX != 0 && plants() == 0, "told to build armgeo there, the armcv puts no site down");
    const float before = world.player(0).books.income[0];
    order(gx, gz);
    const sim::Unit* plant = nullptr;
    for (int t = 0; t < 30 * 200 && !(plant && !plant->underConstruction); ++t) {
        world.tick(1.0f / 30);
        plant = plantAt(gx, gz);
    }
    check(plant && !plant->underConstruction, "on the vent at (" + std::to_string(vent.first) + "," +
                                                  std::to_string(vent.second) + ") it builds it");
    for (int t = 0; t < 30 * 3; ++t) world.tick(1.0f / 30);
    const float after = world.player(0).books.income[0];
    check(after - before >= 240.0f, "the base makes " + std::to_string(after - before) + " energy a second more (250)");
    if (!plant) return;
    // Killed low: its HP worn to 1 for two of the 1-second samples, then the killing
    // hit, so the severity is (0 overkill + 0%) / 2, clamped to 1 (TotalA.exe
    // 0x486552..0x4865a4). armgeo.bos's Killed falls from severity <= 25 (corpsetype
    // 1, no return) into <= 50: corpsetype 2, the wreck's featuredead armgeo_heap
    // (0x486360), 4x4 and not blocking. Over the vent its install is refused
    // (retailMapInstall: an indestructible feature under it), so the plant leaves
    // nothing. (A self-destruct, 30000 against 880, is corpsetype 3: none at all.)
    const int plantId = plant->id;
    world.unit(plantId)->hp = sim::Fixed::fromInt(1);
    for (int t = 0; t < 30 * 3; ++t) world.tick(1.0f / 30);
    world.unit(plantId)->hp = {};
    world.unit(plantId)->deathType = 1;
    world.tick(1.0f / 30);
    const sim::Unit* dead = world.unit(plantId);
    check(dead && !dead->alive() && dead->severity >= 1 && dead->severity <= 25,
          "the plant dies at severity " + std::to_string(dead ? dead->severity : 0));
    const int heap = dead ? dead->deathCorpseFeat : -1;
    const bool isHeap = heap >= 0 && size_t(heap) < world.featureTypes().size() &&
                        sameName(world.featureTypes()[size_t(heap)].name, "armgeo_heap");
    check(isHeap, "its Killed asks for armgeo_heap (corpsetype 2)");
    for (int t = 0; t < 30 * 10; ++t) world.tick(1.0f / 30);
    // The feature over each cell of the plant's footprint, a tail followed back.
    const auto& cells = world.mapPlacementCells();
    const auto& kinds = world.mapPlacementTypes();
    bool heapDown = false;
    for (int j = 0; j < geo->footZ; ++j)
        for (int i = 0; i < geo->footX; ++i) {
            const int x = ox + i, z = oz + j;
            if (x < 0 || z < 0 || x >= world.mapW() || z >= world.mapH()) continue;
            const auto* c = &cells[size_t(z) * size_t(world.mapW()) + size_t(x)];
            if (c->feature == 0xfffe) c = &cells[size_t(z - c->backZ) * size_t(world.mapW()) + size_t(x - c->backX)];
            heapDown = heapDown || (c->feature < kinds.size() && sameName(kinds[c->feature].name, "armgeo_heap"));
        }
    check(!heapDown, "the heap is refused over the indestructible vent");
    check(world.geothermalAt(vent.first, vent.second) && world.canPlaceOrder(geo, gx, gz, 0, builder),
          "the vent outlives it and takes another plant");
}

static uint16_t featureAt(const sim::World& world, int x, int z) {
    const auto& installed = world.installedMapFeatures();
    const size_t i = size_t(z) * size_t(world.mapW()) + size_t(x);
    return x >= 0 && z >= 0 && x < world.mapW() && i < installed.size() ? installed[i] : uint16_t(0xffff);
}

static bool namedAt(const sim::World& world, int x, int z, const std::string& name) {
    const uint16_t v = featureAt(world, x, z);
    return v < world.mapFeatureNames().size() && sameName(world.mapFeatureNames()[v], name);
}

// `seats` seated slots on `mapName` play [Schema `schema`]: setupMatch opens them at
// its StartPos specials (FIXED: seat k at StartPos k+1), parseStartPositions given the
// seats returns them, its [features] (GAF deposits: anchored at their cell) stand and
// no other schema's record does.
static void schemaLayout(const hpi::Vfs& vfs, const sim::TypeRegistry& reg, const char* mapName, int seats,
                         int schema, size_t features) {
    std::printf("%s, %d seats: [Schema %d]'s starts and features\n", mapName, seats, schema);
    const std::string path = hpi::findMap(vfs, mapName);
    if (path.empty()) { check(false, "the map is in the install"); return; }
    const auto bytes = vfs.read(vpath::replaceExtension(path, ".ota"));
    const tdf::Node root = tdf::parseText(std::string(bytes.begin(), bytes.end()), path);
    const tdf::Node* gh = root.child("globalheader");
    const tdf::Node* played = gh ? gh->child("schema " + std::to_string(schema)) : nullptr;
    check(played && sim::pickOtaSchema(gh, seats) == played, "retail's pick for the seats is that schema");
    if (!played) return;
    std::map<int, std::pair<float, float>> byIndex;
    if (const tdf::Node* sp = played->child("specials"))
        for (const auto& [name, node] : sp->children) {
            const std::string what = node.valueOr("specialwhat", "");
            if (what.size() > 8 && sameName(what.substr(0, 8), "startpos"))
                byIndex[std::atoi(what.c_str() + 8)] = {float(node.numberOr("xpos", 0)), float(node.numberOr("zpos", 0))};
        }
    std::vector<std::pair<float, float>> want;
    for (const auto& [n, pos] : byIndex) want.push_back(pos);
    check(sim::parseStartPositions(vfs, path, seats) == want,
          "parseStartPositions for the seats is its " + std::to_string(want.size()) + " starts");
    sim::World world;
    sim::MatchConfig config;
    config.vfs = &vfs;
    config.mapPath = path;
    for (int i = 0; i < seats; ++i) config.slots.push_back({true, i % 2, i, 1.0f, false, false});
    const auto spots = sim::setupMatch(world, reg, config);
    bool opens = spots.size() == size_t(seats) && want.size() >= size_t(seats);
    for (size_t k = 0; opens && k < spots.size(); ++k) opens = spots[k] == want[k];
    check(opens, "each seat opens at the schema's StartPos of its number");
    previewMatchesGame(vfs, world, path, seats);
    const auto records = sim::readSchemaFeatures(played);
    check(records.size() == features, "it has " + std::to_string(features) + " feature records");
    int stand = 0;
    std::set<std::pair<int, int>> own;
    for (const auto& f : records) {
        stand += namedAt(world, f.x, f.z, f.name);
        own.insert({f.x, f.z});
    }
    check(stand == int(records.size()), "all " + std::to_string(stand) + " stand at their cells");
    int others = 0, other = 0;
    for (int i = 0; i < 16; ++i) {
        if (i == schema) continue;
        for (const auto& f : sim::readSchemaFeatures(gh->child("schema " + std::to_string(i)))) {
            if (f.name.empty() || own.count({f.x, f.z})) continue;
            ++others;
            other += namedAt(world, f.x, f.z, f.name);
        }
    }
    check(others > 0 && other == 0, "none of the other schemas' " + std::to_string(others) + " records stands");
}

// Each (map, schema, feature, XPos, ZPos, anchor x, anchor z): a 3D-object feature's
// record and the cell its footprint is installed from.
struct Centred { const char* ota; int schema; const char* name; int x, z, ax, az; };
static const Centred kCentred[] = {
    {"maps/firebase.ota", 0, "DragonsTeeth", 51, 48, 50, 47},     // 2x2
    {"maps/exp1ac02.ota", 0, "Corfhlt_dead", 192, 359, 191, 358},  // 3x3
    {"maps/exp1ac02.ota", 0, "cormls_dead", 164, 369, 162, 367},   // 4x4
};

// The 17 records retail's install refuses (each schema that repeats one counts it).
static const char* const kRefused[] = {
    "Coruwmex_dead at (226,388): on an indestructible feature",
    "Coruwmex_dead at (234,368): on an indestructible feature",
    "DragonsTeeth at (14,190): on an indestructible feature",
    "DragonsTeeth at (15,166): on an indestructible feature",
    "DragonsTeeth at (9,119): on an indestructible feature",
    "RockMetal3 at (49,62): past the map edge",
    "SlateMetal3 at (127,418): on an indestructible feature",
};

static void allMaps(const hpi::Vfs& vfs, const sim::TypeRegistry& reg) {
    int maps = 0, records = 0, standing = 0, refused = 0, centred = 0;
    bool knownRefusals = true;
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
                    for (const auto& c : kCentred) {
                        if (!sameName(ota, c.ota) || c.schema != i) continue;
                        const bool listed = std::any_of(features.begin(), features.end(), [&](const auto& f) {
                            return sameName(f.name, c.name) && f.x == c.x && f.z == c.z;
                        });
                        const bool at = namedAt(world, c.ax, c.az, c.name) && !namedAt(world, c.x, c.z, c.name);
                        check(listed && at, what + ": " + c.name + " at (" + std::to_string(c.x) + "," +
                                                std::to_string(c.z) + ") stands from (" + std::to_string(c.ax) + "," +
                                                std::to_string(c.az) + ")");
                        ++centred;
                    }
                }
                std::printf("  %-48s %3d records, %3d named, %3d known, %3d placed, %3d stand\n", what.c_str(),
                            n.records, named, n.known, n.placed, n.standing);
                check(n.known == named, what + ": every name is a feature file's");
                // Each known record went down, or retail's install refuses it (and says why).
                for (const auto& r : n.refused) {
                    std::printf("    refused: %s\n", r.c_str());
                    knownRefusals = knownRefusals && std::any_of(std::begin(kRefused), std::end(kRefused),
                                                                 [&](const char* k) { return r == k; });
                }
                records += n.records; standing += n.standing; refused += int(n.refused.size()); counted = true;
            } catch (const std::exception& e) {
                check(false, what + ": " + e.what());
            }
        }
        maps += counted;
    }
    std::printf("  %d maps, %d schema feature records, %d standing, %d refused\n", maps, records, standing, refused);
    check(maps == 44, "the 44 shipped maps with schema features load");
    check(records == 1706 && standing == 1689, "1689 of the 1706 records stand");
    check(refused == 17 && knownRefusals, "the install refuses the 17 named records, for their reasons");
    check(centred == int(std::size(kCentred)), "each 3D-object feature case was checked");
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
    schemaLayout(vfs, reg, "Lava Run", 4, 1, 12);
    schemaLayout(vfs, reg, "Painted Desert", 2, 1, 0);
    geothermal(vfs, reg);
    previewDrawsModels(vfs, reg, "Aqua Verdigris", 2, 345);
    runMap(vfs, reg, "King of the Hill", 93);
    runMap(vfs, reg, "Ashap Plateau", 4);
    std::printf("%s\n", g_fail ? "FAIL" : "PASS");
    return g_fail ? 1 : 0;
}
