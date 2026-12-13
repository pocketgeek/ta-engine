#pragma once
// Breach routes: an engine deviation (user-requested 2026-12-10). TotalA.exe
// never picks a feature as a target; a player breaks a wall by hand with a
// ground attack (Suppress, 0x4038a0). Ours: a ground Fight leg or an Attack on
// a unit plans its way with breakable walls (enemy or neutral dragon's teeth,
// fortification walls and their rubble, and anyone's wreckage) as passable at a
// cost, the time its group takes to shoot them down expressed as walking
// distance. When the
// cheapest way crosses a wall, the members that can hurt it ground-attack it
// first (World::planBreaches); the route finders then walk the gap.
//
// The search is a plain A* over footprint ORIGINS (the body's north-west cell,
// World::footprintOrigin), octile steps (10 straight, 14 diagonal, no corner
// cutting), integer costs and a (cost, cell) heap order, so every peer gets the
// same route. Each cell carries -1 (never passable), 0 (open) or k > 0, a cell
// of wall k - 1 (wallCost[k - 1]: the whole wall's). A body position pays the
// walls it overlaps, each in full, over its longer side + 1 -- the positions a
// body overlaps a two-cell-thick wall in crossing it -- so a crossing pays
// about once for each wall it has to clear, and a body lined up with one
// tooth pays half of one straddling two.
#include <algorithm>
#include <cstdint>
#include <cstdlib>
#include <queue>
#include <utility>
#include <vector>

namespace ta::sim {

struct BreachSearch {
    int w = 0, h = 0;                 // cells
    int fx = 1, fz = 1;               // the body's footprint
    std::vector<int32_t> cell;        // w*h: -1 blocked, 0 open, k>0 a cell of wall k-1
    std::vector<int64_t> wallCost;    // per wall
    int sx = 0, sz = 0;               // start origin
    int gx = 0, gz = 0;               // goal cell
    int reach = 1;                    // done when the body's centre cell is within this many cells (Chebyshev)
    int64_t limit = 250000;           // expansions before giving up (no plan)
};

struct BreachRoute {
    bool found = false;
    std::vector<std::pair<int,int>> origins;   // start .. end, every step
    std::vector<int64_t> wall;                 // per origin: the wall cost its body pays there
    int64_t cost = 0, expanded = 0;
};

inline BreachRoute breachRoute(const BreachSearch& s) {
    BreachRoute out;
    const int W = s.w, H = s.h;
    if (W <= 0 || H <= 0 || s.cell.size() != size_t(W) * size_t(H)) return out;
    const int ow = W - s.fx + 1, oh = H - s.fz + 1;   // origins
    if (ow <= 0 || oh <= 0) return out;
    // Summed-area tables over the blocked flag and the wall cost.
    const size_t pw = size_t(W) + 1;
    std::vector<int32_t> blocked(pw * (size_t(H) + 1), 0);
    std::vector<int32_t> walls(pw * (size_t(H) + 1), 0);
    for (int z = 0; z < H; ++z)
        for (int x = 0; x < W; ++x) {
            const int32_t c = s.cell[size_t(z) * W + x];
            const size_t i = size_t(z + 1) * pw + size_t(x + 1);
            blocked[i] = (c < 0) + blocked[i - 1] + blocked[i - pw] - blocked[i - pw - 1];
            walls[i] = (c > 0) + walls[i - 1] + walls[i - pw] - walls[i - pw - 1];
        }
    auto box = [&](const auto& t, int x, int z) {
        const size_t x0 = size_t(x), z0 = size_t(z), x1 = x0 + size_t(s.fx), z1 = z0 + size_t(s.fz);
        return t[z1 * pw + x1] - t[z0 * pw + x1] - t[z1 * pw + x0] + t[z0 * pw + x0];
    };
    const int side = std::max(s.fx, s.fz);
    auto open = [&](int x, int z) { return x >= 0 && z >= 0 && x < ow && z < oh && box(blocked, x, z) == 0; };
    auto wallAt = [&](int x, int z) -> int64_t {
        if (!box(walls, x, z)) return 0;
        int32_t seen[64];
        int n = 0;
        int64_t sum = 0;
        for (int j = z; j < z + s.fz; ++j)
            for (int i = x; i < x + s.fx; ++i) {
                const int32_t k = s.cell[size_t(j) * W + i];
                if (k <= 0 || std::find(seen, seen + n, k) != seen + n) continue;
                if (n < 64) seen[n++] = k;
                sum += size_t(k - 1) < s.wallCost.size() ? s.wallCost[size_t(k - 1)] : 0;
            }
        return sum / (side + 1);
    };
    // The body's centre cell for an origin, and the heuristic to the goal disc.
    auto left = [&](int x, int z) {
        const int dx = std::max(0, std::abs(x + (s.fx - 1) / 2 - s.gx) - s.reach);
        const int dz = std::max(0, std::abs(z + (s.fz - 1) / 2 - s.gz) - s.reach);
        return int64_t(10) * std::max(dx, dz) + int64_t(4) * std::min(dx, dz);
    };
    if (!open(s.sx, s.sz)) return out;
    const size_t n = size_t(ow) * size_t(oh);
    std::vector<int64_t> g(n, INT64_MAX);
    std::vector<int32_t> from(n, -1);
    using Entry = std::pair<int64_t, int32_t>;   // (f, origin index): ties by index
    std::priority_queue<Entry, std::vector<Entry>, std::greater<Entry>> heap;
    const int32_t start = s.sz * ow + s.sx;
    g[size_t(start)] = 0;
    heap.push({left(s.sx, s.sz), start});
    static constexpr int dx8[8] = {1, -1, 0, 0, 1, 1, -1, -1}, dz8[8] = {0, 0, 1, -1, 1, -1, 1, -1};
    int32_t end = -1;
    while (!heap.empty()) {
        const auto [f, at] = heap.top();
        heap.pop();
        const int x = at % ow, z = at / ow;
        if (f - left(x, z) > g[size_t(at)]) continue;   // stale
        if (++out.expanded > s.limit) return out;
        if (left(x, z) == 0) { end = at; break; }
        for (int d = 0; d < 8; ++d) {
            const int nx = x + dx8[d], nz = z + dz8[d];
            if (!open(nx, nz)) continue;
            if (d >= 4 && (!open(nx, z) || !open(x, nz))) continue;
            const int32_t ni = nz * ow + nx;
            const int64_t cost = g[size_t(at)] + (d < 4 ? 10 : 14) + wallAt(nx, nz);
            if (cost >= g[size_t(ni)]) continue;
            g[size_t(ni)] = cost;
            from[size_t(ni)] = at;
            heap.push({cost + left(nx, nz), ni});
        }
    }
    if (end < 0) return out;
    out.found = true;
    out.cost = g[size_t(end)];
    for (int32_t at = end; at >= 0; at = from[size_t(at)]) {
        const int x = at % ow, z = at / ow;
        out.origins.push_back({x, z});
        out.wall.push_back(wallAt(x, z));
        if (at == start) break;
    }
    std::reverse(out.origins.begin(), out.origins.end());
    std::reverse(out.wall.begin(), out.wall.end());
    return out;
}

} // namespace ta::sim
