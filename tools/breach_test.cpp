// breach_test: breach routes (an engine deviation, user-requested 2026-12-10:
// World::planBreaches, sim/breach.h). A ground Fight leg or an Attack on a unit
// plans its way with breakable walls passable at the time its group takes to
// shoot them down; where that way crosses a wall, the members that can hurt it
// ground-attack it first and then walk the gap. TotalA.exe never picks a
// feature as a target.
// Both pathfinding modes, a revealed 96x64 map at height 30 and a column of
// Dragon's Teeth (2x2) at cells 40-41. Four Stumpies (armstump, Light Cannon,
// aoe 32) at cell (12, 30):
//   - a neutral (map) wall or an enemy's, no way round: a Fight to (80, 30)
//     breaks through and arrives;
//   - their own player's wall, no way round: no tooth is hurt;
//   - a neutral wall with a gap at its far end: they walk round, no tooth hurt;
//   - an enemy's wall, no way round, and an Attack on an enemy Peewee behind
//     it: they break through (unseen, the attack then walks to where it was).
// A Peewee (aoe 8, E.M.G.) in the Fight group cannot hurt walls: it stands by
// the breach with the group and follows through the gap the Stumpies make.
// Wreckage (net 428, user request 2026-12-13): a column of Stumpy wrecks (2x2,
// half of them the group's own side's) and a Fight by six Peewees only, whose
// E.M.G. stops on a wreck's edge: the shot hits the wreck it stops on
// (World::applyHit's impact-cell hit), so they shoot a way through and arrive.
// A pass (net 429, user report 2026-12-23): a three-cell gap in a column of the
// group's own teeth, plugged by a Samson wreck, and four Flashes with two
// Samsons on a Fight -- too wide for a way one cell wider than a Samson --
// shoot it and come through; again with the wreck made after the order
// (World::watchHeldUnits plans the held legs again).
// Measured: --aim (one shooter at one tooth, by aim offset; see
// World::breachDamage) and --gap (a lone Stumpy walks a one-tooth gap).
#include "hpi/hpi.h"
#include "sim/matchsetup.h"
#include "sim/sim.h"
#include "tnt/tnt.h"
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>
using namespace ta;
namespace {
int failures = 0;
void check(bool ok, const std::string& what) {
    std::printf("  [%s] %s\n", ok ? "PASS" : "FAIL", what.c_str());
    if (!ok) ++failures;
}
enum class Owner { Neutral, Enemy, Own };
struct Scene {
    tnt::Map map;
    sim::World w;
};
constexpr int W = 96, H = 64, WallX = 40, Top = 4, Bottom = 60, PassTop = 30;
// rows [Top, wallEnd) of the column carry teeth.
void build(Scene& s, const hpi::Vfs& vfs, const sim::TypeRegistry& reg, bool legion, Owner owner, int wallEnd,
           bool pass = false) {
    s.map.width = W;
    s.map.height = H;
    s.map.seaLevel = 0;
    s.map.heights.assign(size_t(W) * H, 30);
    // Rows above Top and from Bottom on: a checkerboard of cliffs nothing walks.
    for (int z = 0; z < H; ++z)
        for (int x = 0; x < W; ++x)
            if (z < Top || z >= Bottom) s.map.heights[size_t(z) * W + x] = ((x + z) & 1) ? 255 : 0;
    s.map.features.assign(size_t(W) * H, 0xffff);
    s.map.featureNames = {"DragonsTeeth"};
    if (owner == Owner::Neutral)
        for (int z = Top; z < wallEnd; z += 2) s.map.features[size_t(z) * W + WallX] = 0;
    if (legion) s.w.setPathfindingMode(sim::PathfindingMode::Legion);
    s.w.setPlayerCount(2);
    s.w.setTeam(0, 0);
    s.w.setTeam(1, 1);
    s.w.setTerrain(s.map.heights, s.map.width, s.map.height, s.map.seaLevel, &s.map.features);
    sim::registerMapFeatures(s.w, s.map, vfs, &reg);
    s.w.setPathService(true);
    s.w.setStartResources(0, 100000, 100000);
    s.w.setStartResources(1, 100000, 100000);
    if (pass) {
        // passRun: the group's own Dragon's Teeth (never a breach) down the column but for a gap of three
        // rows, PassTop..PassTop+2.
        const sim::UnitType* drag = reg.find("armdrag");
        for (int z = Top; z + 2 <= Bottom; ) {
            if (z + 2 > PassTop && z < PassTop + 3) { z = PassTop + 3; continue; }
            const float x = float(WallX * 16 + 16), wz = float(z * 16 + 16);
            const int id = s.w.spawn(drag, x, wz, {}, 0);
            s.w.blockFoot(*drag, x, wz, true);
            s.w.finishAsFeature(id);
            z += 2;
        }
    }
    if (owner != Owner::Neutral) {
        const sim::UnitType* drag = reg.find("armdrag");
        for (int z = Top; z < wallEnd; z += 2) {
            const float x = float(WallX * 16 + 16), wz = float(z * 16 + 16);
            const int id = s.w.spawn(drag, x, wz, {}, owner == Owner::Own ? 0 : 1);
            s.w.blockFoot(*drag, x, wz, true);
            s.w.finishAsFeature(id);
        }
    }
    s.w.buildNavClasses(reg);
    s.w.updateNavigationExploration();
    auto& known = s.w.editNavigationExploration();
    std::fill(known.begin(), known.end(), 0xffff);
    for (int i = 0; i < 5; ++i) s.w.tick(1.f / 30);
}
// Teeth hurt or gone: wall cells of the column no longer blocked, or damaged.
int teethHurt(const sim::World& w, int wallEnd) {
    int n = 0;
    for (int z = Top; z < wallEnd; z += 2) {
        if (!w.obstacles()[size_t(z) * W + WallX]) { ++n; continue; }
        bool hurt = false;
        for (const auto& f : w.features())
            if (f.alive && f.dmg > 0 && f.id == z * W + WallX) hurt = true;
        for (const auto& u : w.units())
            if (u.type && u.type->id == "armdrag" && w.corpseDamage(u.id) > 0 && sim::footprintOrigin(u.z, 2) == z)
                hurt = true;
        n += hurt;
    }
    return n;
}
// A column of Stumpy wrecks at WallX, rows [Top, Bottom), every other one the
// Fight group's own side's; six Peewees Fight to (80, 30).
struct WreckOutcome { int wrecks = 0, hurt = 0, left = 0, ended = -1, passed = 0; bool through = true; };
WreckOutcome wreckRun(const hpi::Vfs& vfs, const sim::TypeRegistry& reg, bool legion) {
    Scene s;
    build(s, vfs, reg, legion, Owner::Neutral, Top);   // no teeth
    const sim::UnitType* stump = reg.find("armstump");
    std::vector<int> dead;
    for (int z = Top, i = 0; z < Bottom; z += 2, ++i) {
        const int id = s.w.spawn(stump, float(WallX * 16 + 16), float(z * 16 + 16), {}, i % 2);
        dead.push_back(id);
    }
    s.w.tick(1.f / 30);
    for (int id : dead) s.w.unit(id)->hp = {};
    for (int i = 0; i < 300; ++i) s.w.tick(1.f / 30);   // the deaths play out, the wrecks go down
    WreckOutcome out;
    auto blocked = [&](int z) { return s.w.obstacles()[size_t(z) * W + WallX] != 0; };
    for (int z = Top; z < Bottom; z += 2) out.wrecks += blocked(z);
    std::vector<int32_t> before;   // the death blasts hurt neighbours too: count only the Fight's
    for (int id : dead) before.push_back(s.w.corpseDamage(id));
    const sim::UnitType* pw = reg.find("armpw");
    std::vector<int> group;
    for (int i = 0; i < 6; ++i) group.push_back(s.w.spawn(pw, float(12 * 16 + (i % 2) * 32), float(26 * 16 + (i / 2) * 32), {}, 0));
    for (int i = 0; i < 10; ++i) s.w.tick(1.f / 30);
    for (int id : group) s.w.attackMove(id, 80 * 16, 30 * 16, false);
    for (int t = 0; t < 18000 && out.ended < 0; ++t) {
        s.w.tick(1.f / 30);
        bool busy = false;
        for (int id : group)
            if (const auto* u = s.w.unit(id); u && !u->orders.empty()) busy = true;
        if (!busy) out.ended = t;
    }
    for (size_t i = 0; i < dead.size(); ++i) {
        const auto* u = s.w.unit(dead[i]);
        out.hurt += !u || u->corpseFading || s.w.corpseDamage(dead[i]) > before[i];
    }
    for (int id : group) {
        const auto* u = s.w.unit(id);
        if (!u) continue;
        out.left = std::max(out.left, int(std::hypot(u->x.toFloat() - 80 * 16, u->z.toFloat() - 30 * 16)));
        out.through &= u->x.floorInt() > (WallX + 2) * 16 + 16;
    }
    return out;
}
// A pass three cells wide (rows PassTop..PassTop+2) in a column of the
// group's own Dragon's Teeth, plugged by a Samson wreck (3x3); four Flashes and two
// Samsons Fight to (80, 30) (user report 2026-12-23, The Pass). A group plans
// a cell wider than its widest body: 4x4, which no way through the pass fits,
// so the planner found nothing at all and nobody shot the wreck. With `late`
// the Samson dies in the pass after the Fight is given: the members held
// behind its wreck plan again (World::watchHeldUnits).
WreckOutcome passRun(const hpi::Vfs& vfs, const sim::TypeRegistry& reg, bool legion, bool late) {
    Scene s;
    build(s, vfs, reg, legion, Owner::Neutral, Top, true);
    const sim::UnitType* sam = reg.find("armsam");
    const sim::UnitType* flash = reg.find("armflash");
    WreckOutcome out;
    const float px = float(WallX * 16 + 24), pz = float(PassTop * 16 + 24);   // cells WallX.., PassTop..: 3x3
    auto plug = [&] {
        const int id = s.w.spawn(sam, px, pz, {}, 1);
        s.w.tick(1.f / 30);
        s.w.unit(id)->hp = {};
        return id;
    };
    int dead = late ? 0 : plug();
    if (!late)
        for (int i = 0; i < 300; ++i) s.w.tick(1.f / 30);   // the death plays out, the wreck goes down
    std::vector<int> group;
    for (int i = 0; i < 4; ++i)
        group.push_back(s.w.spawn(flash, float(10 * 16 + (i % 2) * 40), float(24 * 16 + (i / 2) * 40), {}, 0));
    for (int i = 0; i < 2; ++i) group.push_back(s.w.spawn(sam, float(16 * 16), float(24 * 16 + i * 56), {}, 0));
    for (int i = 0; i < 10; ++i) s.w.tick(1.f / 30);
    for (int id : group) s.w.attackMove(id, 80 * 16, 30 * 16, false);
    if (late) {
        dead = plug();
        for (int i = 0; i < 120; ++i) s.w.tick(1.f / 30);
    }
    const size_t plugCell = size_t(PassTop + 1) * W + WallX + 1;
    out.wrecks = s.w.obstacles()[plugCell] != 0;
    for (int t = 0; t < 18000 && out.ended < 0; ++t) {
        s.w.tick(1.f / 30);
        bool busy = false;
        for (int id : group)
            if (const auto* u = s.w.unit(id); u && !u->orders.empty()) busy = true;
        if (!busy) out.ended = t;
    }
    const auto* wreck = s.w.unit(dead);
    out.hurt = !wreck || wreck->corpseFading || s.w.corpseDamage(dead) > 0 || !s.w.obstacles()[plugCell];
    for (int id : group) {
        const auto* u = s.w.unit(id);
        if (!u) continue;
        out.left = std::max(out.left, int(std::hypot(u->x.toFloat() - 80 * 16, u->z.toFloat() - 30 * 16)));
        out.through &= u->x.floorInt() > (WallX + 6) * 16;
        out.passed += u->x.floorInt() > (WallX + 6) * 16;
    }
    return out;
}
struct Outcome { int ended = -1, left = 0, hurt = 0, peeweeLeft = 0; bool through = true; uint64_t hash = 0; };
Outcome run(const hpi::Vfs& vfs, const sim::TypeRegistry& reg, bool legion, Owner owner, int wallEnd, bool attack) {
    Scene s;
    build(s, vfs, reg, legion, owner, wallEnd);
    const sim::UnitType* stump = reg.find("armstump");
    const sim::UnitType* pw = reg.find("armpw");
    std::vector<int> group;
    for (int i = 0; i < 4; ++i) group.push_back(s.w.spawn(stump, float(12 * 16 + (i % 2) * 40), float(28 * 16 + (i / 2) * 40), {}, 0));
    const int peewee = attack ? 0 : s.w.spawn(pw, float(8 * 16), float(30 * 16), {}, 0);
    if (peewee) group.push_back(peewee);
    int target = 0;
    if (attack) {
        target = s.w.spawn(pw, float(80 * 16), float(30 * 16), {}, 1);
        s.w.unit(target)->fireState = 0;
        s.w.unit(target)->moveState = 0;
    }
    for (int i = 0; i < 10; ++i) s.w.tick(1.f / 30);
    for (int id : group) {
        if (attack) s.w.attack(id, target, false);
        else s.w.attackMove(id, 80 * 16, 30 * 16, false);
    }
    Outcome out;
    for (int t = 0; t < 18000 && out.ended < 0; ++t) {
        s.w.tick(1.f / 30);
        bool busy = false;
        for (int id : group)
            if (const auto* u = s.w.unit(id); u && !u->orders.empty()) busy = true;
        if (!busy) out.ended = t;
    }
    out.hurt = teethHurt(s.w, wallEnd);
    for (int id : group) {
        const auto* u = s.w.unit(id);
        if (!u) continue;
        const int d = int(std::hypot(u->x.toFloat() - 80 * 16, u->z.toFloat() - 30 * 16));
        if (id == peewee) out.peeweeLeft = d;
        else out.left = std::max(out.left, d);
        out.through &= u->x.floorInt() > (WallX + 2) * 16 + 16;
    }
    out.hash = s.w.stateHash();
    return out;
}
}
int main(int argc, char** argv) {
    if (argc < 2) return 2;
    auto vfs = hpi::mountRetailRoot(argv[1]);
    sim::TypeRegistry reg;
    sim::setupRegistry(reg, vfs);
    if (!reg.find("armstump") || !reg.find("armpw") || !reg.find("armdrag")) { std::fprintf(stderr, "FAIL: units missing\n"); return 1; }
    if (argc > 2 && std::strcmp(argv[2], "--gap") == 0) {
        // Experiment: can a 2x2 Stumpy walk a one-tooth gap? (no breaking: a way exists)
        for (bool legion : {false, true}) for (int gapRows : {2, 4}) {
            Scene s;
            s.map.width = W; s.map.height = H; s.map.seaLevel = 0;
            s.map.heights.assign(size_t(W) * H, 30);
            for (int z = 0; z < H; ++z) for (int x = 0; x < W; ++x)
                if (z < Top || z >= Bottom) s.map.heights[size_t(z) * W + x] = ((x + z) & 1) ? 255 : 0;
            s.map.features.assign(size_t(W) * H, 0xffff);
            s.map.featureNames = {"DragonsTeeth"};
            for (int z = Top; z < Bottom; z += 2) if (z < 28 || z >= 28 + gapRows) s.map.features[size_t(z) * W + WallX] = 0;
            if (legion) s.w.setPathfindingMode(sim::PathfindingMode::Legion);
            s.w.setTerrain(s.map.heights, W, H, 0, &s.map.features);
            sim::registerMapFeatures(s.w, s.map, vfs, &reg);
            s.w.setPathService(true);
            s.w.buildNavClasses(reg); s.w.updateNavigationExploration();
            auto& known = s.w.editNavigationExploration(); std::fill(known.begin(), known.end(), 0xffff);
            const int id = s.w.spawn(reg.find("armstump"), 12 * 16, 28 * 16, {}, 0);
            for (int i = 0; i < 10; ++i) s.w.tick(1.f / 30);
            s.w.order(id, 80 * 16, 30 * 16, false);
            int t = 0;
            for (; t < 3000 && !s.w.unit(id)->orders.empty(); ++t) s.w.tick(1.f / 30);
            const auto* u = s.w.unit(id);
            std::printf("%s gap %d cells: ended %d at %d,%d\n", legion ? "legion" : "retail", gapRows, t, u->x.floorInt(), u->z.floorInt());
        }
        return 0;
    }
    if (argc > 2 && std::strcmp(argv[2], "--aim") == 0) {
        // Experiment: one shooter ground-attacking one neutral tooth at an aim offset.
        for (const char* shooter : {"armstump", "armpw", "armbull", "corak"})
        for (int ox : {-8, 0, 8, 16, 24, 32, 40}) for (int oz : {0, 16, 32}) {
            Scene s;
            build(s, vfs, reg, false, Owner::Neutral, Top + 2);
            const int id = s.w.spawn(reg.find(shooter), float(30 * 16), float((Top + 1) * 16 + 16), {}, 0);
            for (int i = 0; i < 10; ++i) s.w.tick(1.f / 30);
            s.w.suppress(id, float(WallX * 16 + ox), float(Top * 16 + oz), false);
            for (int i = 0; i < 900; ++i) s.w.tick(1.f / 30);
            int dmg = -1;
            for (const auto& f : s.w.features()) if (f.id == Top * W + WallX) dmg = f.alive ? f.dmg : -2;
            std::printf("%-9s aim %+3d,%+3d: damage %d\n", shooter, ox, oz, dmg);
        }
        return 0;
    }
    for (bool legion : {false, true}) {
        const char* m = legion ? "legion" : "retail";
        auto say = [&](const char* what, const Outcome& o) {
            std::printf("%-6s %-30s ended %5d, %4d px from the goal (peewee %4d), %d teeth hurt%s, hash %016llx\n", m, what, o.ended,
                        o.left, o.peeweeLeft, o.hurt, o.through ? ", all through" : "", (unsigned long long)o.hash);
        };
        const Outcome neutral = run(vfs, reg, legion, Owner::Neutral, Bottom, false);
        say("neutral wall, no way round", neutral);
        check(neutral.hurt > 0 && neutral.left <= 128, std::string(m) + ": a Fight breaks through a neutral wall and arrives");
        check(neutral.peeweeLeft <= 128, std::string(m) + ": the Peewee follows through the gap");
        const Outcome enemy = run(vfs, reg, legion, Owner::Enemy, Bottom, false);
        say("enemy wall, no way round", enemy);
        check(enemy.hurt > 0 && enemy.left <= 128, std::string(m) + ": a Fight breaks through an enemy wall and arrives");
        const Outcome own = run(vfs, reg, legion, Owner::Own, Bottom, false);
        say("own wall, no way round", own);
        check(own.hurt == 0, std::string(m) + ": a Fight never shoots its own wall");
        const Outcome round = run(vfs, reg, legion, Owner::Neutral, Bottom - 12, false);
        say("neutral wall, a way round", round);
        check(round.hurt == 0 && round.left <= 128, std::string(m) + ": with a short way round a Fight walks it");
        const Outcome attack = run(vfs, reg, legion, Owner::Enemy, Bottom, true);
        say("enemy wall, attack behind it", attack);
        check(attack.hurt > 0 && attack.through, std::string(m) + ": an Attack breaks through towards its target");
        const WreckOutcome wreck = wreckRun(vfs, reg, legion);
        std::printf("%-6s %-30s ended %5d, %4d px from the goal, %d of %d wrecks hurt%s\n", m, "wreckage, Peewees only",
                    wreck.ended, wreck.left, wreck.hurt, wreck.wrecks, wreck.through ? ", all through" : "");
        check(wreck.wrecks >= 20, std::string(m) + ": the column of wrecks blocks the way");
        check(wreck.hurt > 0 && wreck.left <= 128 && wreck.through,
              std::string(m) + ": Peewees on a Fight shoot through wreckage and arrive");
        for (const bool late : {false, true}) {
            const WreckOutcome pass = passRun(vfs, reg, legion, late);
            std::printf("%-6s %-30s ended %5d, %4d px from the goal, wreck %s%s, %d of 6 through\n", m,
                        late ? "pass, wreck after the order" : "pass plugged by a wreck", pass.ended, pass.left,
                        pass.wrecks ? "blocks" : "does not block", pass.hurt ? ", shot" : "", pass.passed);
            check(pass.wrecks, std::string(m) + ": the wreck plugs the pass");
            // Retail's movers give a crowded leg up in a gap three cells wide, wreck or none (six bodies, two
            // of them 3x3): there the wreck is shot and members come through; Legion's arrive.
            const bool done = legion ? pass.left <= 128 && pass.through : pass.passed >= 2;
            check(pass.hurt && done,
                  std::string(m) + (late ? ": a Fight held behind a wreck made after the order shoots it and comes through"
                                         : ": a mixed group wider than the pass shoots the wreck and comes through"));
        }
    }
    std::printf("%s\n", failures ? "FAILED" : "all passed");
    return failures ? 1 : 0;
}
