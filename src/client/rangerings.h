#pragma once
// Shift range rings (an engine feature, not retail): while one or more units are
// selected AND Shift is held, every selected unit is ringed, in the main view and
// on the minimap, with each range it has, as the sim applies it:
//
//   sight      World::sightDistance (the LOS radius; DOUBLE SIGHT doubles it)
//   radar      World::radarDistance + 2 * the unit's height (the sim's radar disc)
//   sonar      World::sonarDistance
//   weapons    one ring per distinct Weapon::range (px); a slot without range is
//              skipped
//   anti-missile  an interceptor weapon (kWInterceptor with a coverage) is shown
//              by its coverage instead of its (map-wide) range, and as the SQUARE
//              World::interceptorScan tests (TotalA.exe 0x49d18d..0x49d1a6: the
//              target point within +/-coverage on x and on z, edges in), not a
//              circle: a circle would leave out the corners it still defends
//   jammers    radardistancejam / sonardistancejam
//
// A build placement ghost is ringed with its type's ranges while it is up, Shift
// or not (GameView::drawRangeCircles, user request 2026-12-02).
//
// Otherwise nothing shows without Shift, and nothing without a selection. Retail instead
// rings a selected unit's radar/sonar/jammers on the minimap at all times
// (0x4671a0) -- the always-on green ring round a selected Commander (radar and
// sonar 400) -- and that is what this replaces. The radar, sonar and jammer rings
// of a unit switched off or still a nanoframe are drawn faded: the sim does not
// apply them until it runs.
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <vector>

namespace ta::client {

enum class RingKind : uint8_t { Sight, Radar, Sonar, Weapon, RadarJam, SonarJam, AntiMissile };

struct RangeRing {
    int radius = 0;        // world px
    RingKind kind = RingKind::Sight;
    uint8_t slot = 0;      // weapon rings: 0 for the longest-reaching, 1, 2 for the others
    bool faded = false;    // the sim does not apply it right now (switched off / nanoframe)
};

// An anti-missile coverage is drawn as an axis-aligned square of half-side `radius`.
constexpr bool rangeRingIsSquare(const RangeRing& ring) { return ring.kind == RingKind::AntiMissile; }

// The rule the user asked for: rings only with a selection and Shift held.
constexpr bool showRangeRings(bool shiftHeld, bool anySelected) { return shiftHeld && anySelected; }

// The per-unit inputs, already in the sim's terms (pixels; distances as the
// World applies them). Fixed arrays, one entry per weapon slot (WEAPON1..3), so
// a frame over a large selection allocates nothing.
constexpr int kRangeRingWeaponSlots = 3;
struct RangeRingStats {
    int sight = 0, radar = 0, sonar = 0, radarJam = 0, sonarJam = 0;
    bool sensorsLive = true;   // switched on and finished: radar/sonar/jammers apply
    std::array<int, kRangeRingWeaponSlots> weaponRanges{};      // each slot's range (0: none)
    std::array<int, kRangeRingWeaponSlots> antiMissileCover{};  // each interceptor slot's coverage (0: none)
};

// ta::sim::kWInterceptor (sim/taweapons.h), spelt out so this header needs no
// sim include; gameview_render.cpp static_asserts that they agree.
constexpr uint32_t kRangeRingInterceptorBit = 30;

// Appends this unit's rings to `out`: sight, radar, sonar, the jammers, the
// anti-missile coverage, then the weapons longest first, duplicates dropped.
inline void appendRangeRings(std::vector<RangeRing>& out, const RangeRingStats& s) {
    if (s.sight > 0) out.push_back({s.sight, RingKind::Sight, 0, false});
    const bool faded = !s.sensorsLive;
    if (s.radar > 0) out.push_back({s.radar, RingKind::Radar, 0, faded});
    if (s.sonar > 0) out.push_back({s.sonar, RingKind::Sonar, 0, faded});
    if (s.radarJam > 0) out.push_back({s.radarJam, RingKind::RadarJam, 0, faded});
    if (s.sonarJam > 0) out.push_back({s.sonarJam, RingKind::SonarJam, 0, faded});
    const size_t coverFrom = out.size();
    for (int c : s.antiMissileCover) {
        if (c <= 0) continue;
        bool dup = false;
        for (size_t i = coverFrom; i < out.size(); ++i) dup = dup || out[i].radius == c;
        if (!dup) out.push_back({c, RingKind::AntiMissile, 0, false});
    }
    int ranges[8];
    int n = 0;
    for (int r : s.weaponRanges)
        if (r > 0 && n < 8 && std::find(ranges, ranges + n, r) == ranges + n) ranges[n++] = r;
    std::sort(ranges, ranges + n, [](int a, int b) { return a > b; });
    for (int i = 0; i < n; ++i) out.push_back({ranges[i], RingKind::Weapon, uint8_t(std::min(i, 2)), false});
}

// The stats of a unit type as the sim applies them. `heightPx` is the unit's
// whole-pixel height (the sim's radar reach grows by twice it); `sensorsLive`
// says it is switched on and finished. (A template so this header needs no sim
// include: World is sim::World, UnitType sim::UnitType.)
template <class World, class UnitType>
RangeRingStats rangeRingStats(const World& w, const UnitType& t, int heightPx, bool sensorsLive) {
    RangeRingStats s;
    s.sight = std::max(0, w.sightDistance(t));
    if (t.radar) s.radar = w.radarDistance(t) + 2 * std::max(0, heightPx);
    if (t.sonar) s.sonar = w.sonarDistance(t);
    s.radarJam = t.radarJam;
    s.sonarJam = t.sonarJam;
    s.sensorsLive = sensorsLive;
    // As World::interceptorScan's callers: an interceptor weapon guards its
    // coverage (its range reaches the whole map, so is not ringed).
    for (size_t i = 0; i < t.weapons.size() && i < size_t(kRangeRingWeaponSlots); ++i) {
        const auto& wp = t.weapons[i];
        if (wp.hasTaFlag(kRangeRingInterceptorBit) && wp.coverage > 0) s.antiMissileCover[i] = wp.coverage;
        else s.weaponRanges[i] = wp.range;
    }
    return s;
}

struct RingColour { uint8_t r, g, b; };
// Sight grey-white, radar green, sonar cyan, weapons red / orange / amber,
// radar jammer purple, sonar jammer pink, anti-missile coverage yellow.
inline RingColour rangeRingColour(const RangeRing& ring) {
    switch (ring.kind) {
        case RingKind::Sight: return {225, 225, 225};
        case RingKind::Radar: return {70, 235, 70};
        case RingKind::Sonar: return {40, 200, 255};
        case RingKind::RadarJam: return {185, 90, 255};
        case RingKind::SonarJam: return {255, 100, 205};
        case RingKind::AntiMissile: return {255, 235, 60};
        case RingKind::Weapon:
            return ring.slot == 0 ? RingColour{255, 60, 45} : ring.slot == 1 ? RingColour{255, 145, 30}
                                                                             : RingColour{255, 195, 70};
    }
    return {255, 255, 255};
}

// Segments for a ring `screenRadius` pixels round on screen: about one per 6 px
// of circumference, at least 16, at most 720 (a ring larger than the map still
// bends by under a pixel per chord).
inline int rangeRingSegments(float screenRadius) {
    const float n = screenRadius * 6.2831853f / 6.0f;
    return n <= 16.0f ? 16 : n >= 720.0f ? 720 : int(n);
}

// Segments for an anti-missile square of half-side `screenHalf` px on screen:
// about one per 6 px of perimeter, a multiple of 8 (so the corners are points),
// at least 16, at most 720.
inline int rangeSquareSegments(float screenHalf) {
    const float n = screenHalf * 8.0f / 6.0f;
    return n <= 16.0f ? 16 : n >= 720.0f ? 720 : (int(n) + 7) / 8 * 8;
}

// Point k of n (n a multiple of 8) round a square of half-side 1: point 0 due +z,
// then on towards +x, the way the circles go (point n/4 at the +x edge's middle).
inline void rangeSquarePoint(int n, int k, float& ux, float& uz) {
    const float s = 8.0f * float(k % n) / float(n);   // perimeter walked, half-sides
    if (s < 1.0f) { ux = s; uz = 1.0f; }
    else if (s < 3.0f) { ux = 1.0f; uz = 2.0f - s; }
    else if (s < 5.0f) { ux = 4.0f - s; uz = -1.0f; }
    else if (s < 7.0f) { ux = -1.0f; uz = s - 6.0f; }
    else { ux = s - 8.0f; uz = 1.0f; }
}

// Whether a square centred at (cx,cy) of half-side h can cross the rectangle
// [x0,x1) x [y0,y1): not when the rectangle lies wholly outside it nor wholly
// inside it. `pad` widens the test for relief lift.
inline bool rangeSquareCrossesRect(float cx, float cy, float h, float x0, float y0, float x1, float y1, float pad) {
    const float o = h + pad, i = h - pad;
    if (x1 < cx - o || x0 > cx + o || y1 < cy - o || y0 > cy + o) return false;
    return !(x0 > cx - i && x1 < cx + i && y0 > cy - i && y1 < cy + i);
}

// Whether a ring centred at (cx,cy) of radius r can cross the rectangle
// [x0,x1) x [y0,y1): not when the rectangle lies wholly outside the circle nor
// when it lies wholly inside it. `pad` widens the test for relief lift.
inline bool rangeRingCrossesRect(float cx, float cy, float r, float x0, float y0, float x1, float y1, float pad) {
    const float nx = std::clamp(cx, x0, x1), ny = std::clamp(cy, y0, y1);
    const float dn = (nx - cx) * (nx - cx) + (ny - cy) * (ny - cy);
    if (dn > (r + pad) * (r + pad)) return false;
    const float fx = std::max(std::abs(x0 - cx), std::abs(x1 - cx)), fy = std::max(std::abs(y0 - cy), std::abs(y1 - cy));
    return fx * fx + fy * fy >= (r - pad) * (r - pad);
}

// Cuts the segment (x0,y0)-(x1,y1) to the rectangle [rx0,rx1] x [ry0,ry1]
// (Liang-Barsky). False when none of it is inside.
inline bool clipRingSegment(float& x0, float& y0, float& x1, float& y1, float rx0, float ry0, float rx1, float ry1) {
    float t0 = 0, t1 = 1;
    const float dx = x1 - x0, dy = y1 - y0;
    const float p[4] = {-dx, dx, -dy, dy}, q[4] = {x0 - rx0, rx1 - x0, y0 - ry0, ry1 - y0};
    for (int i = 0; i < 4; ++i) {
        if (p[i] == 0) {
            if (q[i] < 0) return false;
            continue;
        }
        const float t = q[i] / p[i];
        if (p[i] < 0) t0 = std::max(t0, t);
        else t1 = std::min(t1, t);
        if (t0 > t1) return false;
    }
    const float ax = x0 + t0 * dx, ay = y0 + t0 * dy;
    x1 = x0 + t1 * dx; y1 = y0 + t1 * dy;
    x0 = ax; y0 = ay;
    return true;
}

}  // namespace ta::client
