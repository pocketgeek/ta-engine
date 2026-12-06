// navincr_test -- the incremental component update must be INDISTINGUISHABLE from a
// full relabel.
//
// blockCells() carries a cached component labelling across a pure-block edit when it can
// prove locally that nothing was severed (World::tryIncrementalBlock). That is a
// performance shortcut on a structure the deterministic sim reads: pathExists() decides
// whether an order is reachable, so a labelling that disagrees with the truth by even one
// cell is a DESYNC, not a slow frame. This test exists to make that impossible to ship
// quietly.
//
// Method: two worlds, identical terrain, identical block sequences. The WARM world is
// queried between every edit, so its cache is live and the incremental path runs on each
// block. The COLD world is queried only at the end, so its cache is built once, from
// scratch, against the final obstacle set. Their answers must agree on every pair.
//
// The generated walls deliberately include ones that SEVER the map (the fast path must
// refuse those and fall back) as well as ones that merely dent it.

#include "hpi/hpi.h"
#include "sim/sim.h"

#include <algorithm>
#include <memory>

#include <cstdio>
#include <vector>

using namespace ta::sim;

static int g_fail = 0;
static World::CompStats g_warm;   // summed over every warm world, to prove the paths fire
static void check(bool cond, const std::string& what, const std::string& detail = {}) {
    std::printf("  %-56s %s%s%s\n", what.c_str(), cond ? "ok" : "FAIL",
                detail.empty() ? "" : " -- ", detail.c_str());
    if (!cond) ++g_fail;
}

static UnitType mover(int foot) {
    UnitType t{};
    t.name = "m"; t.id = "m";
    t.maxVel = ta::sim::Fixed::fromFloat(70.0f / 30.0f); t.turnRate = 10000; t.maxHp = 100; t.canMove = true;
    t.footX = foot; t.footZ = foot;
    return t;
}

// A deterministic 32-bit PRNG: the sequence must be identical in both worlds, and
// std::rand()/mt19937 portability is not worth the risk in a determinism test.
struct Rng {
    uint32_t s;
    explicit Rng(uint32_t seed) : s(seed ? seed : 1) {}
    uint32_t next() { s ^= s << 13; s ^= s >> 17; s ^= s << 5; return s; }
    int range(int lo, int hi) { return lo + int(next() % uint32_t(hi - lo + 1)); }
};

struct Edit { int x, z, w, h; bool blocked; };

// Mix of small footprints (buildings), long walls (corridor severing), and CLEARS of
// previously blocked ground -- an unblock merges components, which is the other half of
// the incremental path and the half a block-only test would never exercise.
static std::vector<Edit> makeEdits(uint32_t seed, int n, int W, int H) {
    Rng r(seed);
    std::vector<Edit> out;
    for (int i = 0; i < n; ++i) {
        // Clear something already placed about a third of the time, so merges happen
        // against real geometry rather than empty ground.
        if (!out.empty() && r.range(0, 2) == 0) {
            // BY VALUE: the push_back below can reallocate `out`, and a reference into
            // it would dangle for the re-close append that follows.
            const Edit prev = out[size_t(r.range(0, int(out.size()) - 1))];
            out.push_back({prev.x, prev.z, prev.w, prev.h, false});
            // ...and half the time close it again straight away. Re-closing what was
            // just opened is the shape that catches a split check which compares raw
            // labels instead of roots: the clear merges two components whose cells keep
            // different ids, and the re-block then severs them exactly along that seam.
            // Without this the random sequences ran a real P1 bug for a whole session
            // without once tripping it.
            if (r.range(0, 1) == 0) out.push_back({prev.x, prev.z, prev.w, prev.h, true});
            continue;
        }
        // A wall that SPANS the map, occasionally. The bounded walls below dent
        // connectivity; only a full span actually severs it into two components, which
        // is the precondition for a later clear to MERGE two components and a re-block
        // to sever them again. Without this the generator could open and close gates all
        // day without ever exercising a real merge.
        if (r.range(0, 11) == 0) {
            if (r.range(0, 1) == 0) out.push_back({0, r.range(2, H - 5), W, 3, true});
            else                    out.push_back({r.range(2, W - 5), 0, 3, H, true});
            continue;
        }
        const int kind = r.range(0, 9);
        if (kind < 6) {                                  // a building
            const int s = r.range(1, 5);
            out.push_back({r.range(0, W - s - 1), r.range(0, H - s - 1), s, s, true});
        } else if (kind < 8) {                           // a long horizontal wall
            const int len = r.range(20, W / 2);
            out.push_back({r.range(0, W - len - 1), r.range(0, H - 2), len, r.range(1, 3), true});
        } else {                                         // a long vertical wall
            const int len = r.range(20, H / 2);
            out.push_back({r.range(0, W - 2), r.range(0, H - len - 1), r.range(1, 3), len, true});
        }
    }
    return out;
}

static bool runSeed(uint32_t seed, int foot, bool verbose) {
    const int W = 128, H = 128;
    const UnitType t = mover(foot);
    const auto edits = makeEdits(seed, 40, W, H);

    auto build = [&](bool warm) {
        auto w = std::make_unique<World>();
        w->setTerrain(std::vector<uint8_t>(size_t(W) * size_t(H), 100), W, H, /*seaLevel=*/20);
        for (const auto& e : edits) {
            w->blockCells(e.x, e.z, e.w, e.h, e.blocked);
            // Warm: force the labelling to exist BEFORE the next edit, so the next
            // blockCells has a live cache to carry across incrementally.
            if (warm) (void)w->pathExists(&t, 32.0f, 32.0f, float(W * 16 - 32), float(H * 16 - 32));
        }
        return w;
    };

    auto warm = build(true);
    auto cold = build(false);
    const auto& ws = warm->compStats();
    g_warm.relabels += ws.relabels; g_warm.blockCarried += ws.blockCarried;
    g_warm.splitJoined += ws.splitJoined; g_warm.splitCut += ws.splitCut;
    g_warm.splitFallback += ws.splitFallback; g_warm.unblockCarried += ws.unblockCarried;

    // Probe a lattice of pairs: every combination of a fixed set of points, so the
    // comparison covers cells inside walled-off pockets as well as open ground.
    std::vector<std::pair<float, float>> pts;
    for (int i = 1; i < 8; ++i)
        for (int j = 1; j < 8; ++j)
            pts.emplace_back(float(i * W * 16 / 8), float(j * H * 16 / 8));

    int mismatches = 0, reachable = 0;
    for (size_t a = 0; a < pts.size(); ++a)
        for (size_t b = 0; b < pts.size(); ++b) {
            const bool pw = warm->pathExists(&t, pts[b].first, pts[b].second,
                                             pts[a].first, pts[a].second);
            const bool pc = cold->pathExists(&t, pts[b].first, pts[b].second,
                                             pts[a].first, pts[a].second);
            if (pw != pc) ++mismatches;
            if (pc) ++reachable;
        }
    if (verbose || mismatches)
        std::printf("    seed=%u foot=%d pairs=%zu reachable=%d mismatches=%d\n",
                    seed, foot, pts.size() * pts.size(), reachable, mismatches);
    return mismatches == 0;
}

int main() {
    std::printf("navincr_test -- incremental component update vs full relabel\n");
    int bad = 0;
    for (uint32_t seed = 1; seed <= 40; ++seed)
        for (int foot : {1, 2, 3, 5})
            if (!runSeed(seed, foot, false)) ++bad;
    check(bad == 0, "warm (incremental) == cold (full rebuild) over 40 seeds x 4 footprints",
          bad ? std::to_string(bad) + " seed/foot combinations disagree" : "");
    // ...and that agreement must have been earned on every path, not by a full relabel
    // after each edit: a fast path that never fires passes the comparison above too.
    {
        char d[160];
        std::snprintf(d, sizeof d, "relabels=%llu carried=%llu joined=%llu cut=%llu fallback=%llu unblock=%llu",
                      (unsigned long long)g_warm.relabels, (unsigned long long)g_warm.blockCarried,
                      (unsigned long long)g_warm.splitJoined, (unsigned long long)g_warm.splitCut,
                      (unsigned long long)g_warm.splitFallback, (unsigned long long)g_warm.unblockCarried);
        check(g_warm.blockCarried > 0 && g_warm.splitJoined > 0 && g_warm.splitCut > 0 &&
              g_warm.unblockCarried > 0, "random edits exercise carry, join, cut and unblock", d);
    }

    // A wall that genuinely severs the map must be seen as severing it -- otherwise the
    // test above could pass simply by never proving anything.
    {
        const int W = 128, H = 128;
        const UnitType t = mover(2);
        World w;
        w.setTerrain(std::vector<uint8_t>(size_t(W) * size_t(H), 100), W, H, 20);
        const bool before = w.pathExists(&t, 32.0f, 32.0f, float(W * 16 - 32), float(H * 16 - 32));
        for (int x = 0; x < W; ++x) w.blockCells(x, H / 2, 1, 3, true);
        const bool after = w.pathExists(&t, 32.0f, 32.0f, float(W * 16 - 32), float(H * 16 - 32));
        check(before, "open map: corner to corner reachable");
        check(!after, "wall across the full width: NOT reachable (fast path must refuse)");
        // Punching a hole back through must MERGE the two halves again -- the union-find
        // path, queried with a warm cache so the incremental route is the one under test.
        w.blockCells(W / 2, H / 2, 4, 3, false);
        const bool healed = w.pathExists(&t, 32.0f, 32.0f, float(W * 16 - 32), float(H * 16 - 32));
        check(healed, "gate reopened in that wall: reachable again (unblock must merge)");
        // ...and CLOSING it again must sever them again. This is the case that makes
        // the alias table dangerous: after the merge above, the two halves share a ROOT
        // but their cells still carry the raw ids they were first given. A split check
        // that groups boundary cells by raw label sees two unrelated ids, finds each
        // trivially self-consistent, and concludes nothing was severed -- leaving the
        // cache claiming the halves are still joined. Reachability would then depend on
        // whether a gate had ever been open, which is history, not geometry.
        // ONE call each way, deliberately. Closing the gate in three separate calls
        // leaves cells that share a raw label on both sides of the split, so the check
        // trips for the wrong reason and the bug hides. Opening and closing in a single
        // call puts a clean merged boundary exactly where the split lands, which is the
        // case that caught it.
        w.blockCells(W / 2, H / 2, 4, 3, true);
        const bool resevered = w.pathExists(&t, 32.0f, 32.0f, float(W * 16 - 32), float(H * 16 - 32));
        check(!resevered, "gate closed again: NOT reachable (split check must resolve aliases)");
    }

    // A block whose two sides only meet OUTSIDE the proof window, and the same block
    // where they never meet. The window cannot tell these apart; resolveSplit() must,
    // and must do it without a whole-map relabel. A corridor between two long walls is
    // plugged in the middle: open at both ends its halves still meet around the walls
    // (joined); closed at the left end, the left half is a sealed pocket (cut). Then a
    // T junction plugged where three corridors meet: one piece cut, two still joined.
    // Reopened and re-plugged too, so the cut piece's fresh id is merged by the unblock
    // and must be split off again through the alias table.
    for (int foot : {1, 3}) {
        const int W = 256, H = 128;
        const UnitType t = mover(foot);
        auto at = [](int c) { return float(c * 16 + 8); };
        auto reach = [&](const World& w, int ax, int az, int bx, int bz) {
            return w.pathExists(&t, at(bx), at(bz), at(ax), at(az));
        };
        for (int closed = 0; closed < 2; ++closed) {
            for (int tee = 0; tee < 2; ++tee) {
                // The geometry, before the plug: walls at z=60 and z=68 for x in
                // [20,200], the corridor between them; `closed` seals x=20; `tee` opens
                // a vertical corridor x in [107,113] from z=10 down into it.
                auto walls = [&](World& w) {
                    w.setTerrain(std::vector<uint8_t>(size_t(W) * size_t(H), 100), W, H, 20);
                    w.blockCells(20, 60, 181, 1, true);
                    w.blockCells(20, 68, 181, 1, true);
                    if (closed) w.blockCells(20, 60, 1, 9, true);
                    if (tee) {
                        w.blockCells(107, 60, 7, 1, false);
                        w.blockCells(106, 10, 1, 51, true);
                        w.blockCells(114, 10, 1, 51, true);
                    }
                };
                const int px = tee ? 107 : 110, pw = tee ? 7 : 1;   // the plug
                World warm, cold;
                walls(warm); walls(cold);
                (void)reach(warm, 5, 5, 250, 120);   // build the labelling before the plug
                const auto before = warm.compStats();
                for (int round = 0; round < 2; ++round) {
                    warm.blockCells(px, 61, pw, 7, true);
                    (void)reach(warm, 5, 5, 250, 120);
                    if (round == 0) {                // reopen, query, close again
                        warm.blockCells(px, 61, pw, 7, false);
                        (void)reach(warm, 5, 5, 250, 120);
                    }
                }
                cold.blockCells(px, 61, pw, 7, true);
                // left half of the corridor, right half, the tee's stem, open ground
                const int pts[4][2] = {{60, 64}, {160, 64}, {110, 30}, {5, 5}};
                const bool expect[4][4] = {
                    {true, !closed, !closed, !closed},
                    {!closed, true, true, true},
                    {!closed, true, true, true},
                    {!closed, true, true, true}};
                int wrong = 0;
                for (int a = 0; a < 4; ++a)
                    for (int b = 0; b < 4; ++b) {
                        if (!tee && (a == 2 || b == 2)) continue;   // no stem without the tee
                        const bool ww = reach(warm, pts[a][0], pts[a][1], pts[b][0], pts[b][1]);
                        const bool cc = reach(cold, pts[a][0], pts[a][1], pts[b][0], pts[b][1]);
                        if (ww != expect[a][b] || cc != expect[a][b]) ++wrong;
                    }
                const auto& after = warm.compStats();
                char what[96], d[96];
                std::snprintf(what, sizeof what, "plugged %s%s corridor, foot %d: %s",
                              closed ? "sealed" : "open", tee ? " tee" : "", foot,
                              closed ? "pocket cut off" : "halves still joined");
                std::snprintf(d, sizeof d, "%d wrong answers, relabels +%llu joined +%llu cut +%llu",
                              wrong, (unsigned long long)(after.relabels - before.relabels),
                              (unsigned long long)(after.splitJoined - before.splitJoined),
                              (unsigned long long)(after.splitCut - before.splitCut));
                // Both plugs are settled by resolveSplit, never by a relabel: the
                // sealed corridor is cut twice, the open one joined twice (the tee's
                // open stem and right half join while the pocket is cut).
                const bool path = after.relabels == before.relabels &&
                    (closed ? after.splitCut - before.splitCut == 2
                            : after.splitJoined - before.splitJoined == 2);
                check(wrong == 0 && path, what, d);
            }
        }
    }

    // Movement classes whose grids have the same walkable cells share one labelling
    // (World::compGrid): one relabel and one carry across each edit serve them all, with
    // the answers of their own. A ramp (15 a cell) that the "flat" class (maxslope 10)
    // cannot climb splits the map for it alone; "steep" (100) and "steeper" (200) both
    // climb it, so their grids match. An edit to one of their own cells parts them.
    {
        const int W = 96, H = 96;
        std::vector<uint8_t> heights(size_t(W) * size_t(H));
        for (int z = 0; z < H; ++z)
            for (int x = 0; x < W; ++x)
                heights[size_t(z) * W + x] = uint8_t(std::clamp(100 + 15 * (x - 59), 100, 250));
        auto files = std::make_shared<ta::hpi::Vfs::Files>();
        for (const auto& [name, slope] : {std::pair<std::string, int>{"flat", 10}, {"steep", 100}, {"steeper", 200}}) {
            const std::string fbi = "[UNITINFO]{\ncopyright=Copyright 1997 Humongous Entertainment. All rights reserved.;\nunitname=" + name + ";\nobjectname=" + name +
                ";\nmaxdamage=100;\nmaxvelocity=2;\nfootprintx=2;\nfootprintz=2;\nmaxslope=" +
                std::to_string(slope) + ";\n}";
            (*files)["units/" + name + ".fbi"] = {fbi.begin(), fbi.end()};
        }
        ta::hpi::Vfs vfs; vfs.setMapFiles(files);
        TypeRegistry reg; reg.loadDir(vfs, "units");
        const UnitType* flat = reg.find("flat");
        const UnitType* steep = reg.find("steep");
        const UnitType* steeper = reg.find("steeper");
        check(flat && steep && steeper, "synthetic movement classes load");
        if (flat && steep && steeper) {
            auto make = [&] {
                auto w = std::make_unique<World>();
                w->setTerrain(heights, W, H, /*seaLevel=*/20);
                w->buildNavClasses(reg);
                return w;
            };
            const float west = 32.0f, east = float(W * 16 - 32), mid = float(H * 8);
            auto across = [&](const World& w, const UnitType* t, float z0, float z1) {
                return w.pathExists(t, west, z0, east, z1);
            };
            auto warm = make();
            check(&warm->navFor(steep) != &warm->navFor(steeper) && &warm->navFor(steep) != &warm->navFor(flat),
                  "three distinct movement-class grids");
            const auto r0 = warm->compStats().relabels;
            const bool s0 = across(*warm, steep, mid, mid), x0 = across(*warm, steeper, mid, mid);
            const auto r1 = warm->compStats().relabels;
            const bool f0 = across(*warm, flat, mid, mid);
            const auto r2 = warm->compStats().relabels;
            check(s0 && x0 && !f0, "the ramp parts the map for the flat class alone");
            check(r1 - r0 == 1 && r2 - r1 == 1, "matching grids share one labelling, the other has its own",
                  "relabels " + std::to_string(r1 - r0) + " then " + std::to_string(r2 - r1));
            // Random edits, queried between each through one class and checked at the end
            // through the other against a cold world: the shared labelling carried across
            // every edit answers for both.
            const auto edits = makeEdits(7, 40, W, H);
            auto cold = make();
            for (const auto& e : edits) {
                warm->blockCells(e.x, e.z, e.w, e.h, e.blocked);
                cold->blockCells(e.x, e.z, e.w, e.h, e.blocked);
                (void)across(*warm, steep, mid, mid);
            }
            // steep's queries kept the shared labelling current: steeper reads it as is.
            const auto rEdits = warm->compStats().relabels;
            (void)across(*warm, steeper, mid, mid);
            check(warm->compStats().relabels == rEdits, "the other matching class reads the carried labelling");
            int wrong = 0;
            for (int a = 1; a < 8; ++a)
                for (int b = 1; b < 8; ++b)
                    for (const UnitType* t : {steep, steeper, flat}) {
                        const float za = float(a * H * 16 / 8), zb = float(b * H * 16 / 8);
                        if (across(*warm, t, za, zb) != across(*cold, t, za, zb)) ++wrong;
                    }
            check(wrong == 0, "shared labelling == cold labelling for every class after 40 edits",
                  std::to_string(wrong) + " pairs disagree");
            // A wall in steeper's own cells (no other grid's): the classes part.
            auto split = make();
            (void)across(*split, steep, mid, mid);
            const_cast<NavGrid&>(split->navFor(steeper)).block(30, 0, 1, H, true);
            const bool sAfter = across(*split, steep, mid, mid), xAfter = across(*split, steeper, mid, mid);
            check(sAfter && !xAfter, "an edit to one grid's own cells ends the sharing");
        }
    }

    std::printf(bad || g_fail ? "navincr_test: FAILURES\n" : "navincr_test: all passed\n");
    return g_fail ? 1 : 0;
}
