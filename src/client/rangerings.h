#pragma once
// Shift range rings (an engine feature, not retail): while one or more units are
// selected AND Shift is held, every selected unit is ringed, in the main view and
// on the minimap, with each range it has, as the sim applies it:
//
//   sight      World::sightDistance (the LOS radius; DOUBLE SIGHT doubles it)
//   radar      World::radarDistance + 2 * the unit's height (the sim's radar disc)
//   sonar      World::sonarDistance
//   weapons    one ring per distinct Weapon::range (px); a slot without range is
//              skipped, and an anti-missile weapon (antiweapons + coverage) is
//              ringed at its coverage instead of its (map-wide) range
//   jammers    radardistancejam / sonardistancejam
//
// Nothing shows without Shift, and nothing without a selection. Retail instead
// rings a selected unit's radar/sonar/jammers on the minimap at all times
// (0x4671a0) -- the always-on green ring round a selected Commander (radar and
// sonar 400) -- and that is what this replaces. The radar, sonar and jammer rings
// of a unit switched off or still a nanoframe are drawn faded: the sim does not
// apply them until it runs.
#include <algorithm>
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

// The rule the user asked for: rings only with a selection and Shift held.
constexpr bool showRangeRings(bool shiftHeld, bool anySelected) { return shiftHeld && anySelected; }

// The per-unit inputs, already in the sim's terms (pixels; distances as the
// World applies them).
struct RangeRingStats {
    int sight = 0, radar = 0, sonar = 0, radarJam = 0, sonarJam = 0;
    bool sensorsLive = true;            // switched on and finished: radar/sonar/jammers apply
    std::vector<int> weaponRanges;      // every weapon slot's range (0: none)
    std::vector<int> antiMissileCover;  // coverage of an anti-missile type's weapons (0: none)
};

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
    for (const auto& wp : t.weapons) {
        if (t.antiWeapons && wp.coverage > 0) s.antiMissileCover.push_back(wp.coverage);
        else s.weaponRanges.push_back(wp.range);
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
