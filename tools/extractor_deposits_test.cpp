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

#include "client/metalspots.h"
#include "hpi/hpi.h"
#include "net/lockstep.h"
#include "sim/matchsetup.h"
#include "sim/sim.h"

#include <cstdio>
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

int main(int argc, char** argv) {
    std::printf("extractor_deposits_test\n");
    if (argc < 2) {
        std::printf("usage: extractor_deposits_test <install>\n");
        return 2;
    }
    hpi::Vfs vfs = hpi::mountRetailRoot(argv[1]);
    sim::TypeRegistry reg;
    sim::setupRegistry(reg, vfs);
    runMap(vfs, reg, "King of the Hill", 93);
    runMap(vfs, reg, "Ashap Plateau", 4);
    std::printf("%s\n", g_fail ? "FAIL" : "PASS");
    return g_fail ? 1 : 0;
}
