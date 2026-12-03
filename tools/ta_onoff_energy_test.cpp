// Units with both EnergyMake and EnergyUse (docs/retail-economy.md section 2,
// TotalA.exe 0x401360): the radar tower armrad has EnergyMake=5 EnergyUse=5.
// The settle requests EnergyUse only while the unit is activated (+0x10e bit 0,
// 0x4013c5) but credits EnergyMake to every finished unit, on or off
// (0x4016c5). On: the unit card reads +5 / -5 and the store does not move.
// Off: +5 / -0 and the store gains 5 a second. In a shortage the unit stays on
// and its make is still credited (tools/re/economy_emu.py radar).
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

int main() {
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
    std::printf(failures ? "FAILED (%d)\n" : "all passed\n", failures);
    return failures ? 1 : 0;
}
