// Units with both EnergyMake and EnergyUse (docs/retail-economy.md section 2,
// TotalA.exe 0x401360): the radar tower armrad has EnergyMake=5 EnergyUse=5.
// The settle requests EnergyUse only while the unit is activated (+0x10e bit 0,
// 0x4013c5) but credits EnergyMake to every finished unit, on or off
// (0x4016c5). On: the unit card reads +5 / -5 and the store does not move.
// Off: +5 / -0 and the store gains 5 a second. In a shortage the unit stays on
// and its make is still credited (tools/re/economy_emu.py radar).
//
// The cases above use script-less types, for which World::retailActivated is
// u.active. With the retail install (ta_onoff_energy_test <data>) a scripted
// flyer takes the other path: armawac (EnergyMake = EnergyUse = 23, not
// onoffable) is activated by its flight mission (0x43d210(unit, 2) sets the
// bit through 0x48b090(1, 1), 0x43d26d..0x43d275) without the on/off word, so
// hovering at speed 0 it still requests 23; landed (0x43d260..0x43d265:
// 0x48b090(1, 0)) it requests nothing and still makes 23.
//
//   ta_onoff_energy_test [<retail-install-dir>]
#include "hpi/hpi.h"
#include "sim/matchsetup.h"
#include "sim/sim.h"

#include <cstdio>
#include <string>
#include <vector>

using namespace ta;
static int failures = 0;
static void check(bool ok, const std::string& what) {
    std::printf("%s %s\n", ok ? "PASS" : "FAIL", what.c_str());
    failures += !ok;
}

static sim::UnitType tower(float make, float use, bool onOff) {
    sim::UnitType t;
    t.id = "tower"; t.maxHp = 100; t.footX = t.footZ = 2;   // maxVel 0: a structure
    t.energyMake = make; t.energyUse = use;
    t.onOffable = onOff; t.activateWhenBuilt = true;
    return t;
}

struct FlyerRun { int hoverSettles = 0, hoverPaid = 0, landedSettles = 0, landedFree = 0; };

// armawac on flat land, ordered 300 px east at `orderTick`. It takes off
// (script bit set, u.active untouched), arrives, hovers a few ticks at speed
// exactly 0, then lands (bit cleared). Each settle (nextSettle advances) that
// falls inside one of those states is scored.
static FlyerRun flyerRun(const sim::TypeRegistry& registry, const sim::UnitType* awac, int orderTick) {
    sim::World w;
    w.setSerialThreads(true);
    w.setPlayerCount(1);
    w.setTerrain(std::vector<uint8_t>(256 * 256, 60), 256, 256, 20);
    w.buildNavClasses(registry);
    w.setPathService(true);
    w.setStartResources(0, 1e6f, 1e6f);
    const int a = w.spawn(awac, 1000, 1000, 0.0f, 0);
    enum State { Other, Hover, Landed };
    auto state = [&]() {
        const sim::Unit& u = *w.unit(a);
        if (u.flightGroundMode == 2 && u.speed == sim::Fixed() && !u.active && w.unitScriptActivated(a)) return Hover;
        if (u.flightGroundMode == 1 && u.speed == sim::Fixed() && !u.active && !w.unitScriptActivated(a)) return Landed;
        return Other;
    };
    FlyerRun r;
    bool tookOff = false;
    for (int i = 0; i < orderTick + 840; ++i) {
        if (i == orderTick) w.order(a, 1300, 1000, false);
        const State before = state();
        const uint32_t settle = w.books(0).nextSettle;
        w.tick(1.f / 30.f);
        tookOff = tookOff || w.unit(a)->flightGroundMode == 2;
        if (w.books(0).nextSettle == settle || state() != before) continue;
        const auto& b = w.unit(a)->books.r[0];
        if (before == Hover) { ++r.hoverSettles; r.hoverPaid += b.lastProd == 23.0f && b.lastReq == 23.0f; }
        if (before == Landed && tookOff) { ++r.landedSettles; r.landedFree += b.lastProd == 23.0f && b.lastReq == 0.0f; }
    }
    return r;
}

static void flyerCase(const char* data) {
    auto vfs = ta::hpi::mountRetailRoot(data);
    sim::TypeRegistry registry; sim::setupRegistry(registry, vfs);
    const sim::UnitType* awac = registry.find("armawac");
    if (!awac) { check(false, "flyer: armawac in the install"); return; }
    check(awac->energyMake == 23.0f && awac->energyUse == 23.0f && !awac->onOffable,
          "flyer: armawac makes 23, uses 23, is not onoffable");
    // The zero-speed hover lasts only a few ticks before it starts down, so
    // slide the order through one settle period until a settle lands in it.
    FlyerRun r;
    int orderTick = 60;
    for (; orderTick < 90; ++orderTick) {
        r = flyerRun(registry, awac, orderTick);
        if (r.hoverSettles > 0) break;
    }
    std::printf("  order at tick %d: hover settles %d (paid %d), landed settles %d (free %d)\n", orderTick,
                r.hoverSettles, r.hoverPaid, r.landedSettles, r.landedFree);
    check(r.hoverSettles > 0 && r.hoverPaid == r.hoverSettles,
          "flyer: hovering at speed 0, activated by its flight mission (script bit set, u.active clear): +23 / -23");
    check(r.landedSettles > 0 && r.landedFree == r.landedSettles,
          "flyer: landed (script bit cleared): +23 / -0");
}

int main(int argc, char** argv) {
    const auto radar = tower(5, 5, true);
    const auto maker = tower(0, 60, true);
    auto settleN = [](sim::World& w, int n) { for (int i = 0; i < 30 * n; ++i) w.tick(1.f / 30.f); };
    auto setup = [](sim::World& w, float energy) {
        w.setTerrain(std::vector<uint8_t>(64 * 64, 100), 64, 64, 20);
        w.setPlayerCount(1);
        w.setStartResources(0, energy, 1000);
    };
    {
        sim::World w; setup(w, 100);   // cap max(100, 200): room to gain
        const int id = w.spawn(&radar, 400, 400, 0.0f, 0);
        settleN(w, 2);
        const auto& b = w.unit(id)->books.r[0];
        check(b.lastProd == 5.0f && b.lastReq == 5.0f, "on: the radar makes 5 and uses 5 (card +5 / -5)");
        const float before = w.books(0).stored[0];
        check(w.books(0).income[0] == 5.0f && w.books(0).expense[0] == 5.0f, "on: top bar income 5, expense 5");
        settleN(w, 2);
        check(w.books(0).stored[0] == before, "on: it runs free, the store does not move");
        w.setActive(id, false);
        settleN(w, 1);
        const float off0 = w.books(0).stored[0];
        settleN(w, 1);
        check(b.lastProd == 5.0f && b.lastReq == 0.0f, "off: still makes 5, uses nothing (card +5 / -0)");
        check(w.books(0).stored[0] == off0 + 5.0f, "off: the store gains 5 a second");
    }
    {
        sim::World w; setup(w, 0);
        const int r = w.spawn(&radar, 400, 400, 0.0f, 0);
        const int m = w.spawn(&maker, 600, 600, 0.0f, 0);
        settleN(w, 3);
        const auto* u = w.unit(r);
        check(u->active, "stall: the radar is not switched off");
        check(u->books.r[0].lastProd == 5.0f && u->books.r[0].lastReq == 5.0f,
              "stall: its make is credited and its use still requested");
        check(w.unit(m)->books.r[0].debt > 0 && w.books(0).stored[0] == 0.0f, "stall: the store is empty, the maker in debt");
    }
    if (argc > 1) flyerCase(argv[1]);
    std::printf(failures ? "FAILED (%d)\n" : "all passed\n", failures);
    return failures ? 1 : 0;
}
