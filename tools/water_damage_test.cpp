// TotalA.exe's deadly water (docs/retail-water-damage.md).
//
// The unit update 0x48ad30 (0x48aeb5..0x48af32): once a second -- the game tick
// a multiple of 30 -- when the .ota's waterdoesdamage and waterdamage (rules
// +0xd4c / +0xd50, read for every game type at 0x43659c / 0x4365b2) are both
// nonzero, a unit whose height's whole part is at or below the sea level and
// whose type is not canhover takes the whole waterdamage as a kind-11 record
// with no hitter (0x489bb0): a death of it counts no kill and no loss.
//
//  1. A ship and a submarine in the sea lose exactly waterdamage at each tick
//     that is a multiple of 30 and nothing between; a kbot on land and a hover
//     on the sea lose nothing.
//  2. The record is kind 11 and keeps the last hitter; one left with less than
//     waterdamage dies on that tick, with no kill or loss counted.
//  3. setupMatch sets it in skirmish from a shipped map's .ota (Acid Pools 10,
//     Aqua Verdigris 6), from a random Acid map's recipe (10), and not on a map
//     without it (Ashap Plateau, a random Green map).
//  4. The map digest (sim::mapDigest, Msg::Loaded) is the same for two builds of
//     one random map and differs for another seed.
//
//   water_damage_test <retail-install-dir>
#include "hpi/hpi.h"
#include "sim/matchsetup.h"
#include "sim/retailveterancy.h"
#include "sim/sim.h"
#include "tnt/mapgen.h"

#include <cstdio>
#include <string>
#include <vector>

using namespace ta::sim;

namespace {

constexpr float kTick = 1.f / 30;
int failures = 0;
void check(bool ok, const std::string& what) {
    std::printf("[%s] %s\n", ok ? "PASS" : "FAIL", what.c_str());
    if (!ok) ++failures;
}

int hpOf(World& w, int id) { const Unit* u = w.unit(id); return u && u->alive() ? u->hp.floorInt() : -1; }

MatchConfig skirmish(const ta::hpi::Vfs& vfs, const std::string& map) {
    MatchConfig cfg;
    cfg.vfs = &vfs;
    cfg.mapPath = map;
    cfg.startSeed = 7;
    cfg.slots.resize(2);
    for (int i = 0; i < 2; ++i) { cfg.slots[size_t(i)].used = true; cfg.slots[size_t(i)].faction = 0; cfg.slots[size_t(i)].team = i; }
    return cfg;
}

std::string randomMap(uint8_t world, uint64_t seed) {
    ta::mapgen::Params p;
    p.seed = seed;
    p.mapType = world;
    p.widthCells = p.heightCells = 128;
    p.waterDensity = 128;
    return ta::mapgen::encodeMapId(p);
}

} // namespace

int main(int argc, char** argv) {
    if (argc != 2) return 2;
    auto vfs = ta::hpi::mountRetailRoot(argv[1]);
    TypeRegistry registry; setupRegistry(registry, vfs);
    for (const char* id : {"armpt", "armsub", "armpw", "armsh"})
        if (!registry.find(id)) { std::printf("FAIL missing type %s\n", id); return 1; }
    check(registry.find("armsh")->canHover && !registry.find("armpt")->canHover, "armsh is canhover, armpt is not");

    {
        // Land (height 60) west of x = 2048 px, sea floor (5) east of it, sea level 20.
        World w;
        w.setSerialThreads(true);
        w.setPlayerCount(2);
        std::vector<uint8_t> heights(256 * 256, 60);
        for (int z = 0; z < 256; ++z)
            for (int x = 128; x < 256; ++x) heights[size_t(z) * 256 + size_t(x)] = 5;
        w.setTerrain(heights, 256, 256, 20);
        w.buildNavClasses(registry);
        w.setStartResources(0, 1e6f, 1e6f); w.setStartResources(1, 1e6f, 1e6f);
        w.setWaterDamage(10);
        const int ship = w.spawn(registry.find("armpt"), 3000, 1000, 0.f, 0);
        const int sub = w.spawn(registry.find("armsub"), 3000, 1600, 0.f, 0);
        const int kbot = w.spawn(registry.find("armpw"), 800, 1000, 0.f, 0);
        const int hover = w.spawn(registry.find("armsh"), 3000, 2200, 0.f, 1);
        const int doomed = w.spawn(registry.find("armpt"), 3400, 1000, 0.f, 1);
        // An enemy hit them last: the water's record keeps that hitter (no attacker).
        if (Unit* d = w.unit(doomed)) { d->lastHitBy = ship; d->lastHitPlayer = 0; }
        if (Unit* s = w.unit(sub)) { s->lastHitBy = hover; s->lastHitPlayer = 1; }
        const int ships0 = hpOf(w, ship), sub0 = hpOf(w, sub), kbot0 = hpOf(w, kbot), hover0 = hpOf(w, hover);
        int shipPrev = ships0, subPrev = sub0;
        bool cadence = true, dry = true;
        int seconds = 0;
        uint32_t doomedDiedAt = 0;
        bool doomedSet = false;
        for (int i = 0; i < 125; ++i) {
            w.tick(kTick);
            const uint32_t t = w.tickCount();
            const bool second = t % 30 == 0;
            seconds += second;
            const int s = hpOf(w, ship), b = hpOf(w, sub);
            if (s != shipPrev - (second ? 10 : 0) || b != subPrev - (second ? 10 : 0)) {
                std::printf("  tick %u: ship %d -> %d, sub %d -> %d\n", t, shipPrev, s, subPrev, b);
                cadence = false;
            }
            shipPrev = s; subPrev = b;
            if (hpOf(w, kbot) != kbot0 || hpOf(w, hover) != hover0) dry = false;
            // Left with 4 HP just past a second: it dies at the next one, not before.
            if (!doomedSet && second) {
                if (Unit* d = w.unit(doomed)) d->hp = Fixed::fromInt(4);
                doomedSet = true;
            } else if (doomedSet && !doomedDiedAt && hpOf(w, doomed) < 0) doomedDiedAt = t;
        }
        std::printf("  %d seconds: ship %d -> %d, sub %d -> %d, kbot %d, hover %d\n", seconds, ships0, shipPrev,
                    sub0, subPrev, hpOf(w, kbot), hpOf(w, hover));
        check(cadence && ships0 - shipPrev == 10 * seconds && sub0 - subPrev == 10 * seconds,
              "a ship and a submarine lose 10 at each tick that is a multiple of 30, nothing between");
        check(dry, "a kbot on land and a hover on the sea lose nothing");
        check(doomedDiedAt != 0 && doomedDiedAt % 30 == 0, "a ship with 4 HP dies on the next second's tick (" +
              std::to_string(doomedDiedAt) + ")");
        const Unit* s = w.unit(sub);
        check(s && s->lastHitKind == tadeath::kWater && s->lastHitBy == hover && s->lastHitPlayer == 1,
              "the water's record is kind 11 and keeps the last hitter");
        check(w.player(0).kills == 0 && w.player(1).losses == 0, "no kill and no loss counted for it");
    }

    {
        const auto acidPools = ta::hpi::findMap(vfs, "Acid Pools");
        const auto aqua = ta::hpi::findMap(vfs, "Aqua Verdigris");
        const auto ashap = ta::hpi::findMap(vfs, "Ashap Plateau");
        check(!acidPools.empty() && !aqua.empty() && !ashap.empty(), "Acid Pools, Aqua Verdigris and Ashap Plateau are installed");
        const auto damageOf = [&](const std::string& map) {
            World w; w.setSerialThreads(true);
            setupMatch(w, registry, skirmish(vfs, map));
            return w.waterDamage();
        };
        if (!acidPools.empty()) check(damageOf(acidPools) == 10, "a skirmish on Acid Pools: waterdamage 10");
        if (!aqua.empty()) check(damageOf(aqua) == 6, "a skirmish on Aqua Verdigris: waterdamage 6");
        if (!ashap.empty()) check(damageOf(ashap) == 0, "a skirmish on Ashap Plateau: none");
        if (ta::mapgen::worldAvailable(ta::mapgen::Acid, vfs))
            check(damageOf(randomMap(ta::mapgen::Acid, 5)) == 10, "a random Acid map: waterdamage 10");
        else check(false, "the install builds random Acid maps");
        check(damageOf(randomMap(ta::mapgen::Green, 5)) == 0, "a random Green map: none");
    }

    {
        const auto digestOf = [&](const std::string& map) {
            World w; w.setSerialThreads(true);
            setupMatch(w, registry, skirmish(vfs, map));
            return w.mapDigest();
        };
        const uint64_t a = digestOf(randomMap(ta::mapgen::Acid, 5)), b = digestOf(randomMap(ta::mapgen::Acid, 5));
        const uint64_t c = digestOf(randomMap(ta::mapgen::Acid, 6));
        std::printf("  map digests: %016llx %016llx %016llx\n", (unsigned long long)a, (unsigned long long)b,
                    (unsigned long long)c);
        check(a != 0 && a == b, "two builds of one random map have one map digest");
        check(a != c, "another seed's map has another");
    }

    std::printf("%s (%d failure%s)\n", failures ? "FAIL" : "PASS", failures, failures == 1 ? "" : "s");
    return failures ? 1 : 0;
}
